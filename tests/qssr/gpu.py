#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
"""A simulated PS5 GPU for QSSR's commands, enough of one to look at its pictures on the Mac.

    gpu.py <folder to write the C to> <folder test_qssr filled>...

Reads the commands test_qssr got from the player's library, finds the shaders they start in that library's memory, has
llvm-mc read them and writes each one as C: a wave of 64 lanes is a vector of 64 numbers. tests/qssr/gpu_run.h is the rest
of the GPU. What it writes is made from Sony's code: it stays in the test's folder and never goes into the repository."""
import json, os, re, struct, subprocess, sys

MC = os.environ.get('LLVM_MC', '/opt/homebrew/opt/llvm@18/bin/llvm-mc')
ATTR = '+dot1-insts,+dot2-insts,+dot5-insts,+dot6-insts,+dot7-insts,+gfx10_3-insts,+mad-mac-f32-insts'


def words_of(path, at=0, size=None):
    with open(path, 'rb') as f:
        f.seek(at)
        b = f.read() if size is None else f.read(size)
    return struct.unpack('<%dI' % (len(b) // 4), b[:len(b) & ~3])


def packets(w):
    i = 0
    while i < len(w):
        assert w[i] >> 30 == 3, 'not a packet at %d: %08x' % (i, w[i])
        n = 1 if w[i] >> 16 & 0x3FFF == 0x3FFF else (w[i] >> 16 & 0x3FFF) + 2
        yield w[i] >> 8 & 0xFF, w[i + 1:i + n]
        i += n


class Memory:
    def __init__(self, folder):
        self.parts = []
        for l in open(os.path.join(folder, 'memory.txt')):
            va, size, at, name = l.split()
            self.parts.append((int(va, 16), int(size, 16), int(at, 16), os.path.join(folder, name)))

    def words(self, va, n):
        for base, size, at, path in self.parts:
            if base <= va < base + size:
                return words_of(path, at + va - base, min(4 * n, base + size - va))
        raise SystemExit('no memory at %x' % va)


def shaders(folder, mem):
    """code address -> wave32?"""
    found = {}
    for l in open(os.path.join(folder, 'frames.txt')):
        at, used = int(l.split()[0], 16), int(l.split()[1])
        regs = {}
        for op, p in packets(mem.words(at, used)):
            if op == 0x76:
                for i, v in enumerate(p[1:]):
                    regs[(p[0] & 0xFFFF) + i] = v
            elif op == 0x63:
                t = mem.words(p[0] | p[1] << 32, 2 * p[3])
                for i in range(0, len(t), 2):
                    regs[t[i] & 0xFFFF] = t[i + 1]
            elif op == 0x15:
                code = regs[0x20C] << 8 | (regs[0x20D] & 0xFF) << 40
                w32 = bool(p[3] & 0x8000)
                assert found.setdefault(code, w32) == w32
    return found


def size_of(w, o):
    """bytes of the instruction at o, from its own bits (llvm-mc prints how it would write it, which can be longer)"""
    a, b = w[o // 4], w[o // 4 + 1]
    top = a >> 26
    srcs = lambda x: 255 in (x & 511, x >> 9 & 511, x >> 18 & 511)
    if a >> 31 == 0:  # VOP2, VOP1, VOPC
        op = a >> 25
        return 8 if a & 511 in (255, 249, 233, 234) or op in (0x20, 0x21, 0x2C, 0x2D, 0x37, 0x38) else 4
    if a >> 30 == 2:
        if a >> 23 in (0x17F, 0x17E, 0x17D) or a >> 28 == 0xB:  # SOPP, SOPC, SOP1, SOPK
            return 8 if (a >> 23 == 0x17D and a & 0xFF == 255) or (a >> 23 == 0x17E and 255 in (a & 0xFF, a >> 8 & 0xFF)) else 4
        return 8 if 255 in (a & 0xFF, a >> 8 & 0xFF) else 4
    if top in (0x35, 0x33):  # VOP3, VOP3P
        return 12 if srcs(b) else 8
    if top == 0x3C:  # MIMG
        return 8 + 4 * (a >> 1 & 3)
    return 8


class Listing(dict):
    """offset -> (text, size in bytes), read when it is asked for: past a program's end lies data"""
    def __init__(self, code, w32):
        self.words, self.raw = list(code) + [0], struct.pack('<%dI' % len(code), *code)
        self.attr = ATTR + (',+wavefrontsize32,-wavefrontsize64' if w32 else '')

    def __missing__(self, o):
        r = subprocess.run([MC, '--arch=amdgcn', '-mcpu=gfx1013', '-mattr=' + self.attr, '--disassemble', '--show-encoding'],
                           input='\n'.join(' '.join('0x%02x' % x for x in self.raw[k:k + 4]) for k in range(o, len(self.raw), 4)), capture_output=True, text=True)
        m = re.search(r'<stdin>:(\d+):\d+: warning', r.stderr)  # a line has 4 bytes
        stop, q = (int(m[1]) - 1) * 4 if m else len(self.raw), 0
        for l in r.stdout.split('\n'):
            if 'encoding: [' not in l:
                continue
            if q >= stop:
                break
            n = size_of(self.words, o + q)
            self[o + q] = (l.split(';')[0].strip(), n)
            q += n
        if o not in self:
            raise SystemExit('nothing decodes at %x' % o)
        return self[o]


SPECIAL = {'vcc_lo': 106, 'vcc_hi': 107, 'm0': 124, 'null': 125, 'exec_lo': 126, 'exec_hi': 127, 'vcc': 106, 'exec': 126}
FLOATS = {'0.5': 0.5, '-0.5': -0.5, '1.0': 1, '-1.0': -1, '2.0': 2, '-2.0': -2, '4.0': 4, '-4.0': -4, '0.15915494': 0.15915494309189532,
          '0.1591549': 0.15915494309189532, '0.15915494309189532': 0.15915494309189532}


def split_operands(s):
    out, depth, cur = [], 0, ''
    for ch in s:
        if ch in '[(':
            depth += 1
        elif ch in '])':
            depth -= 1
        if ch == ',' and not depth:
            out.append(cur.strip())
            cur = ''
        else:
            cur += ch
    if cur.strip():
        out.append(cur.strip())
    return out


class Op:
    """one operand: a register (kind 's' or 'v', its number, how many) or a constant's bits"""
    def __init__(self, t):
        self.neg = self.abs = self.sext = False
        while True:
            if t.startswith('neg(') or t.startswith('abs(') or t.startswith('sext('):
                name, t = t.split('(', 1)
                t = t[:-1]
                setattr(self, name, True)
            elif t.startswith('-|') or t.startswith('-v') or t.startswith('-s') or t.startswith('-vcc') or t.startswith('-['):
                self.neg, t = True, t[1:]
            elif t.startswith('|'):
                self.abs, t = True, t[1:-1]
            else:
                break
        self.text, self.n, self.list = t, 1, None
        m = re.match(r'^([sv])(\d+)$', t) or re.match(r'^([sv])\[(\d+):(\d+)\]$', t)
        if m:
            self.kind, self.i = m[1], int(m[2])
            self.n = int(m[3]) - self.i + 1 if m.lastindex == 3 else 1
        elif t in SPECIAL:
            self.kind, self.i, self.n = 's', SPECIAL[t], 2 if t in ('vcc', 'exec') else 1
        elif t == 'off':
            self.kind, self.bits, self.half = 'k', 0, 0
        elif t == 'src_scc':
            self.kind = 'scc'
        elif t.startswith('['):
            self.kind, self.list = 'v', [int(x.strip()[1:]) for x in t[1:-1].split(',')]
            self.i, self.n = self.list[0], len(self.list)
        elif t in FLOATS:
            self.kind, self.num = 'k', FLOATS[t]
            self.bits = struct.unpack('<I', struct.pack('<f', self.num))[0]
            self.half = struct.unpack('<H', struct.pack('<e', self.num))[0]
        elif re.match(r'^-?(0x[0-9a-f]+|\d+)$', t):
            self.kind, self.bits = 'k', int(t, 0) & 0xFFFFFFFF
            self.half = self.bits
        else:
            raise SystemExit('operand? ' + t)

    def regs(self):
        return self.list or list(range(self.i, self.i + self.n))

    # a scalar's 32 and 64 bits
    def s32(self):
        return 'scc' if self.kind == 'scc' else '0x%xu' % self.bits if self.kind == 'k' else '0u' if self.i == 125 else 's[%d]' % self.i

    def s64(self):
        if self.kind == 'k':
            v = self.bits | (0xFFFFFFFF00000000 if self.bits >> 31 and 'x' not in self.text and '.' not in self.text else 0)
            return '0x%xull' % v
        return 'S64(%d)' % self.i

    # 64 lanes: their bits, as numbers, as halves
    def u(self):
        assert not self.neg and not self.abs
        return 'v[%d]' % self.i if self.kind == 'v' else 'ALL(%s)' % self.s32()

    def f(self):
        x = 'FL(%s)' % ('v[%d]' % self.i if self.kind == 'v' else 'ALL(%s)' % self.s32())
        x = 'ABSF(%s)' % x if self.abs else x
        return 'NEGF(%s)' % x if self.neg else x

    def packed(self):
        """32 bits holding the two halves"""
        return 'v[%d]' % self.i if self.kind == 'v' else 'ALL(0x%xu)' % self.half if self.kind == 'k' else 'ALL(%s)' % self.s32()


MODS = r'(clamp|mul:\d|div:\d|op_sel:\[[^\]]*\]|op_sel_hi:\[[^\]]*\]|neg_lo:\[[^\]]*\]|neg_hi:\[[^\]]*\]|dst_sel:\w+|dst_unused:\w+|src0_sel:\w+|src1_sel:\w+|dmask:\w+|dim:\w+|a16|d16|r128|glc|slc|dlc|unorm|lwe|tfe|idxen|offen|offset:\w+|offset0:\d+|offset1:\d+)$'


def parse(text):
    name, _, rest = text.partition(' ')
    mods = {}
    while True:
        rest = rest.strip()
        m = re.search(r'(?:^|[ ,])' + MODS, rest)
        if not m:
            break
        k, _, v = m[1].partition(':')
        mods[k] = [int(x) for x in v[1:-1].split(',')] if v.startswith('[') else v or True
        rest = rest[:m.start()].rstrip(' ,')
    return name, rest, mods


F32_2 = {'add': 'A + B', 'sub': 'A - B', 'subrev': 'B - A', 'mul': 'A * B', 'max': 'MAXF(A, B)', 'min': 'MINF(A, B)'}
INT_2 = {'v_add_nc_u32': 'A + B', 'v_sub_nc_u32': 'A - B', 'v_subrev_nc_u32': 'B - A', 'v_and_b32': 'A & B', 'v_or_b32': 'A | B',
         'v_xor_b32': 'A ^ B', 'v_lshlrev_b32': 'B << (A & 31)', 'v_lshrrev_b32': 'B >> (A & 31)', 'v_ashrrev_i32': 'UI(SI(B) >> SI(A & 31))',
         'v_max_i32': 'UI(MAXI(SI(A), SI(B)))', 'v_min_i32': 'UI(MINI(SI(A), SI(B)))', 'v_max_u32': 'MAXI(A, B)', 'v_min_u32': 'MINI(A, B)',
         'v_mul_u32_u24': '(A & 0xFFFFFF) * (B & 0xFFFFFF)', 'v_mul_i32_i24': 'UI((SI(A << 8) >> 8) * (SI(B << 8) >> 8))',
         'v_mul_hi_u32': 'MULHI(A, B)', 'v_bcnt_u32_b32': 'BCNT(A) + B', 'v_mul_lo_u32': 'A * B'}
INT_3 = {'v_lshl_add_u32': '(A << (B & 31)) + C', 'v_add_lshl_u32': '(A + B) << (C & 31)', 'v_add3_u32': 'A + B + C',
         'v_lshl_or_b32': '(A << (B & 31)) | C', 'v_and_or_b32': '(A & B) | C', 'v_or3_b32': 'A | B | C',
         'v_med3_i32': 'UI(MED3(SI(A), SI(B), SI(C)))', 'v_max3_u32': 'MAXI(MAXI(A, B), C)', 'v_mad_i32_i24': 'UI((SI(A << 8) >> 8) * (SI(B << 8) >> 8)) + C',
         'v_mad_u32_u24': '(A & 0xFFFFFF) * (B & 0xFFFFFF) + C', 'v_bfe_u32': 'BFE(A, B, C)'}
CMP = {'lt': 'A < B', 'eq': 'A == B', 'le': 'A <= B', 'gt': 'A > B', 'lg': '(A < B) | (A > B)', 'ne': 'A != B', 'neq': '~(A == B)', 'ge': 'A >= B',
       'nle': '~(A <= B)', 'nlt': '~(A < B)', 'nge': '~(A >= B)', 'ngt': '~(A > B)'}
SOP2 = {'s_add_i32': ('A + B', 'ADD_OVER(A, B)'), 's_sub_i32': ('A - B', 'SUB_OVER(A, B)'), 's_add_u32': ('A + B', '(uint64_t)A + B >> 32'),
        's_sub_u32': ('A - B', 'A < B'),
        's_subb_u32': ('A - B - scc', '(uint64_t)B + scc > A'), 's_addc_u32': ('A + B + scc', '(uint64_t)A + B + scc >> 32'), 's_mul_i32': ('A * B', None), 's_bfm_b32': ('((1u << (A & 31)) - 1) << (B & 31)', None), 's_mul_hi_u32': ('(uint32_t)((uint64_t)A * B >> 32)', None),
        's_and_b32': ('A & B', 'R != 0'), 's_or_b32': ('A | B', 'R != 0'), 's_xor_b32': ('A ^ B', 'R != 0'), 's_andn2_b32': ('A & ~B', 'R != 0'),
        's_lshl_b32': ('A << (B & 31)', 'R != 0'), 's_lshr_b32': ('A >> (B & 31)', 'R != 0'), 's_ashr_i32': ('(uint32_t)((int32_t)A >> (B & 31))', 'R != 0'),
        's_bfe_u32': ('SBFE(A, B)', 'R != 0'), 's_max_i32': ('(int32_t)A > (int32_t)B ? A : B', '(int32_t)A > (int32_t)B'),
        's_min_i32': ('(int32_t)A < (int32_t)B ? A : B', '(int32_t)A < (int32_t)B'),
        's_max_u32': ('A > B ? A : B', 'A > B'), 's_min_u32': ('A < B ? A : B', 'A < B'), 's_cselect_b32': ('scc ? A : B', None),
        's_lshl1_add_u32': ('(A << 1) + B', '((uint64_t)A << 1) + B >> 32 != 0'), 's_lshl2_add_u32': ('(A << 2) + B', '((uint64_t)A << 2) + B >> 32 != 0'),
        's_lshl3_add_u32': ('(A << 3) + B', '((uint64_t)A << 3) + B >> 32 != 0'), 's_lshl4_add_u32': ('(A << 4) + B', '((uint64_t)A << 4) + B >> 32 != 0')}
SOP64 = {'s_and_b64': 'A & B', 's_or_b64': 'A | B', 's_xor_b64': 'A ^ B', 's_andn2_b64': 'A & ~B', 's_orn2_b64': 'A | ~B', 's_nor_b64': '~(A | B)',
         's_nand_b64': '~(A & B)', 's_xnor_b64': '~(A ^ B)'}


def generate(name, ops, w32, code):
    """the C of one shader; ops: offset -> (text, size)"""
    # what can be reached
    todo, seen, labels, calls = [0], {}, set(), set()
    while todo:
        o = todo.pop()
        while o not in seen:
            t, n = ops[o]
            seen[o] = (t, n)
            m = re.match(r'^(s_c?branch\w*|s_call_b64) (?:s\[\d+:\d+\], )?(\d+)$', t)
            if m:
                d = int(m[2])
                to = o + 4 + 4 * (d - 65536 if d > 32767 else d)
                labels.add(to), todo.append(to)
                if m[1] == 's_call_b64':
                    labels.add(o + 4), calls.add(o + 4)
                if m[1] == 's_branch':
                    break
            if t.startswith('s_endpgm') or t.startswith('s_swappc') or t.startswith('s_setpc'):
                break
            o += n
    order = sorted(seen)
    out, stops = [], [0]
    mask = (lambda op: '(uint64_t)%s' % op.s32()) if w32 else (lambda op: op.s64())
    put_mask = lambda i, x: 's[%d] = (uint32_t)(%s);' % (i, x) if w32 else 'PUT64(%d, %s);' % (i, x)

    def line(o, t, n):
        name_, rest, mods = parse(t)
        base = re.sub(r'_(e32|e64|sdwa)$', '', name_)
        a = [Op(x) for x in split_operands(rest)] if not re.match(r's_(waitcnt|branch|cbranch|inst_prefetch|setprio|barrier|endpgm|nop|call|clause)', base) else []
        assert not any(k in mods for k in ('unorm', 'tfe', 'lwe')) and ('clamp' not in mods or base in ('v_fma_f16', 'v_mul_f16', 'v_add_f16') or re.match(r'v_pk_(mul|add|fma|fmac)_f16', base)), t
        d = a[0] if a else None
        # -- scalar
        if re.match(r's_(waitcnt|inst_prefetch|setprio|nop|clause)', base):
            return ''
        if base == 's_endpgm':
            return 'return -1;'
        if base == 's_barrier':
            stops.append(o + n), labels.add(o + n)
            return 'w->scc = scc; return %d;' % (o + n)
        m = re.match(r'^(s_c?branch\w*|s_call_b64) (?:s\[(\d+):\d+\], )?(\d+)$', t)
        if m:
            k = int(m[3])
            to = 'goto L%x;' % (o + 4 + 4 * (k - 65536 if k > 32767 else k))
            if m[1] == 's_call_b64':
                return 'PUT64(%s, code + 0x%x); %s' % (m[2], o + 4, to)
            cond = {'s_branch': '1', 's_cbranch_scc0': '!scc', 's_cbranch_scc1': 'scc', 's_cbranch_execz': '!EXEC', 's_cbranch_execnz': 'EXEC',
                    's_cbranch_vccz': '!VCC', 's_cbranch_vccnz': 'VCC'}[m[1]]
            return 'if (%s) %s' % (cond, to)
        if base in ('s_swappc_b64', 's_setpc_b64'):
            r = 'const uint64_t to = %s - code; ' % a[-1].s64()
            return '{ %s%s fail("a return to nowhere"); }' % (r, ' '.join('if (to == 0x%x) goto L%x;' % (c, c) for c in sorted(calls)))
        if base == 's_getpc_b64':
            return 'PUT64(%d, code + 0x%x);' % (d.i, o + 4)
        changes = 'NEW_EXEC;' if d and d.kind == 's' and d.i <= 127 and d.i + d.n > 126 and base.startswith('s_') and not base.startswith('s_cmp') else ''
        if base in ('s_mov_b32', 's_movk_i32'):
            return 's[%d] = %s; %s' % (d.i, a[1].s32(), changes)
        if base == 's_not_b32':
            return 's[%d] = ~%s; scc = s[%d] != 0; %s' % (d.i, a[1].s32(), d.i, changes)
        if base == 's_mov_b64':
            return 'PUT64(%d, %s); %s' % (d.i, a[1].s64(), changes)
        if base == 's_bfm_b64':
            return 'PUT64(%d, ((1ull << (%s & 63)) - 1) << (%s & 63)); %s' % (d.i, a[1].s32(), a[2].s32(), changes)
        if base == 's_not_b64':
            return 'PUT64(%d, ~%s); scc = S64(%d) != 0; %s' % (d.i, a[1].s64(), d.i, changes)
        if base == 's_and_saveexec_b64':
            return '{ const uint64_t A = %s, B = S64(126); PUT64(%d, B); PUT64(126, A & B); scc = (A & B) != 0; NEW_EXEC; }' % (a[1].s64(), d.i)
        if base == 's_bcnt1_i32_b64':
            return 's[%d] = (uint32_t)__builtin_popcountll(%s); scc = s[%d] != 0;' % (d.i, a[1].s64(), d.i)
        if base == 's_cselect_b64':
            return 'PUT64(%d, scc ? %s : %s); %s' % (d.i, a[1].s64(), a[2].s64(), changes)
        if base in SOP64:
            return '{ const uint64_t A = %s, B = %s, R = %s; PUT64(%d, R); scc = R != 0; %s }' % (a[1].s64(), a[2].s64(), SOP64[base], d.i, changes)
        if base == 's_addk_i32':
            k = a[1].bits & 0xFFFF
            return '{ const uint32_t A = s[%d], B = 0x%xu; s[%d] = A + B; scc = ADD_OVER(A, B); }' % (d.i, k | (0xFFFF0000 if k >> 15 else 0), d.i)
        if base in SOP2:
            x, c = SOP2[base]
            return '{ const uint32_t A = %s, B = %s, R = %s; (void)A, (void)B; s[%d] = R; %s%s }' % (a[1].s32(), a[2].s32(), x, d.i, 'scc = %s; ' % c if c else '', changes)
        m = re.match(r's_cmpk?_(\w+)_([iu])32$', base)
        if m:
            c = {'i': '(int32_t)', 'u': ''}[m[2]]
            return '{ const uint32_t A = %s, B = %s; scc = %sA %s %sB; }' % (a[0].s32(), a[1].s32(), c, {'eq': '==', 'lg': '!=', 'gt': '>', 'ge': '>=', 'lt': '<', 'le': '<='}[m[1]], c)
        if base == 's_pack_ll_b32_b16':
            return 's[%d] = (%s & 0xFFFF) | %s << 16;' % (d.i, a[1].s32(), a[2].s32())
        if base == 's_bitcmp1_b32':
            return 'scc = %s >> (%s & 31) & 1;' % (a[0].s32(), a[1].s32())
        if base == 's_bitcmp0_b32':
            return 'scc = !(%s >> (%s & 31) & 1);' % (a[0].s32(), a[1].s32())
        m = re.match(r's_load_dword(?:x(\d+))?$', base)
        if m:
            return 'LOAD(%d, %s, S64(%d) + %s + %s);' % (d.i, m[1] or 1, a[1].i, a[2].s32(), mods.get('offset', 0))
        if base == 's_buffer_load_dword':
            return 'LOAD(%d, 1, (S64(%d) & 0xFFFFFFFFFFFFull) + %s + %s);' % (d.i, a[1].i, a[2].s32(), mods.get('offset', 0))
        # -- memory
        if base.startswith('global_'):
            kind, count = base.split('_')[1], {'dword': 1, 'dwordx2': 2, 'dwordx3': 3, 'dwordx4': 4}[base.split('_')[2]]
            off = mods.get('offset', 0)
            if kind == 'load':
                return 'GLOBAL_LOAD(%d, %d, S64(%d), v[%d], %s);' % (d.i, count, a[2].i, a[1].i, off)
            return 'GLOBAL_STORE(%d, %d, S64(%d), v[%d], %s);' % (a[1].i, count, a[2].i, d.i, off)
        m = re.match(r'ds_(read|write)(2st64|2)?_b(32|64|96|128)$', base)
        if m:
            k = int(m[3]) // 32
            unit = k * 4 * (64 if m[2] == '2st64' else 1)
            if m[2]:
                offs = [int(mods.get('offset0', 0)) * unit, int(mods.get('offset1', 0)) * unit]
            else:
                offs = [int(str(mods.get('offset', 0)), 0)]
            if m[1] == 'read':
                return '{ const vec at = v[%d]; %s }' % (a[1].i, ' '.join('DS_READ(%d, %d, at, %d);' % (d.i + j * k, k, x) for j, x in enumerate(offs)))
            return ' '.join('DS_WRITE(%d, %d, v[%d], %d);' % (a[1 + j].i, k, d.i, x) for j, x in enumerate(offs))
        if base in ('ds_add_u32', 'ds_add_u64'):
            return 'DS_ADD(%d, %d, v[%d], %s);' % (a[1].i, 1 if '32' in base else 2, d.i, mods.get('offset', 0))
        if base == 'buffer_atomic_add_x2':
            assert a[1].text == 'off' and not mods, t
            return 'ATOMIC_ADD64(%d, (S64(%d) & 0xFFFFFFFFFFFFull) + %s);' % (d.i, a[2].i, a[3].s32())
        if base == 'buffer_load_format_xy':
            assert a[1].text == 'off' and not mods, t
            return 'BUFFER_FORMAT(%d, 0, %d, ALL(0u), %s, 3);' % (d.i, a[2].i, a[3].s32())
        if base.startswith('buffer_load_format'):
            assert mods.get('idxen') and not mods.get('offen'), t
            return 'BUFFER_FORMAT(%d, %d, %d, v[%d], %s + %s, 15);' % (d.i, 1 if 'd16' in base else 0, a[2].i, a[1].i, a[3].s32(), mods.get('offset', 0))
        if base.startswith('image_'):
            at = a[1].regs()
            if 'a16' in mods:
                at = [(r, h) for r in at for h in (0, 1)]
                xyz = ['HALF_INT(v[%d], %d)' % x for x in at]
            else:
                xyz = ['v[%d]' % r for r in at]
            arr = mods['dim'].endswith('ARRAY')
            z = xyz[2] if arr else 'ALL(0u)'
            tail = '%d, %d, %s, %d, %d, %d' % (d.i, a[2].i, mods['dmask'], 'd16' in mods, 'r128' in mods, arr)
            if base == 'image_load':
                return '{ const vec X = %s, Y = %s, Z = %s; IMAGE_LOAD(%s); }' % (xyz[0], xyz[1], z, tail)
            if base == 'image_store':
                return '{ const vec X = %s, Y = %s, Z = %s; IMAGE_STORE(%s); }' % (xyz[0], xyz[1], z, tail)
            if base in ('image_gather4_lz', 'image_gather4_lz_o'):
                assert 'a16' not in mods and not arr, t
                o_, x_, y_ = xyz if base.endswith('_o') else ['ALL(0u)'] + xyz
                return '{ const vec O = %s, X = %s, Y = %s; IMAGE_GATHER(%d, %d, %s, %d, %d, %d); }' % (o_, x_, y_, d.i, a[2].i, mods['dmask'], 'd16' in mods, 'r128' in mods, a[3].i)
            assert base == 'image_sample_lz', t
            return '{ const vec X = %s, Y = %s, Z = %s; IMAGE_SAMPLE(%s, %d); }' % (xyz[0], xyz[1], z, tail, a[3].i)
        # -- vector
        if base == 'v_readlane_b32':
            return 's[%d] = v[%d][%s & 63];' % (d.i, a[1].i, a[2].s32())
        if base == 'v_readfirstlane_b32':
            return 's[%d] = v[%d][EXEC ? __builtin_ctzll(EXEC) : 0];' % (d.i, a[1].i)
        if base == 'v_movreld_b32':
            return 'SET(v[%d + s[124]], %s);' % (d.i, a[1].u())
        if base == 'v_movrels_b32':
            return 'SET(v[%d], v[%d + s[124]]);' % (d.i, a[1].i)
        m = re.match(r'v_cmp(x?)_(\w+?)_([fiu])(32)$', base)
        if m:
            b = a if m[1] else a[1:]
            if m[2] == 'class':
                # -|x|: finite, or a NaN or endless
                assert b[1].kind == 'k' and b[1].bits in (56, 7) and b[0].neg and b[0].abs, t
                x = '%sFINITE(FL(v[%d]))' % ('' if b[1].bits == 56 else '~', b[0].i)
            else:
                g = {'f': lambda q: q.f(), 'u': lambda q: q.u(), 'i': lambda q: 'SI(%s)' % q.u()}[m[3]]
                x = '({ const __auto_type A = %s; const __auto_type B = %s; UI(%s); })' % (g(b[0]), g(b[1]), CMP[m[2]])
            if m[1]:
                return '{ const uint64_t R = BITS(%s) & EXEC; %s NEW_EXEC; }' % (x, put_mask(126, 'R'))
            return '{ const uint64_t R = BITS(%s) & EXEC; %s }' % (x, put_mask(d.i, 'R'))
        m = re.match(r'v_cmp(x?)_(\w+)_f16$', base)
        if m:
            x = []
            for i, q in enumerate(a if m[1] else a[1:]):
                y = 'FROM_HALF(%s, %d)' % (q.packed(), (mods.get('op_sel', []) + [0, 0])[i] or mods.get('src%d_sel' % i) == 'WORD_1')
                y = 'ABSF(%s)' % y if q.abs else y
                x.append('NEGF(%s)' % y if q.neg else y)
            x = '({ const vecf A = %s, B = %s; UI(%s); })' % (*x, CMP[m[2]])
            if m[1]:
                return '{ const uint64_t R = BITS(%s) & EXEC; %s NEW_EXEC; }' % (x, put_mask(126, 'R'))
            return '{ const uint64_t R = BITS(%s) & EXEC; %s }' % (x, put_mask(d.i, 'R'))
        if base in ('v_add_co_ci_u32',):
            return '{ const vec A = %s, B = %s; const uint64_t in = %s; const vec R = A + B + (LANES(in) & 1); const uint64_t C = BITS(UI(R < A) | (UI(R == A) & LANES(in))) & EXEC; SET(v[%d], R); %s }' % (
                a[2].u(), a[3].u(), mask(a[4]), d.i, put_mask(a[1].i, 'C'))
        sel = [mods.get('src0_sel', 'DWORD'), mods.get('src1_sel', 'DWORD')] if name_.endswith('_sdwa') else None

        def part(q, i):
            """an integer operand of an SDWA instruction"""
            x = q.u()
            if sel and sel[i] != 'DWORD':
                h = {'WORD_0': 0, 'WORD_1': 1}[sel[i]]
                x = 'UI(SI(%s << %d) >> 16)' % (x, 16 - 16 * h) if q.sext else '(%s >> %d & 0xFFFF)' % (x, 16 * h)
            return x

        def store(x):
            ds = mods.get('dst_sel', 'DWORD')
            if ds == 'DWORD':
                return 'SET(v[%d], %s);' % (d.i, x)
            assert mods['dst_unused'] == 'UNUSED_PRESERVE'
            return 'SET(v[%d], PUT_HALF(v[%d], %s, %d));' % (d.i, d.i, x, {'WORD_0': 0, 'WORD_1': 1}[ds])
        if base == 'v_mov_b32':
            return store(part(a[1], 0))
        if base == 'v_cndmask_b32':
            m = mask(a[3])
            f = [('UI(%s)' % q.f()) if q.neg or q.abs else part(q, i) for i, q in enumerate(a[1:3])]
            return store('({ const vec m = LANES(%s); (%s & ~m) | (%s & m); })' % (m, f[0], f[1]))
        if base in INT_2:
            return '{ const vec A = %s, B = %s; %s }' % (part(a[1], 0), part(a[2], 1), store(INT_2[base]))
        if base in INT_3:
            return '{ const vec A = %s, B = %s, C = %s; SET(v[%d], %s); }' % (a[1].u(), a[2].u(), a[3].u(), d.i, INT_3[base])
        # numbers of 64 bits
        m = re.match(r'v_cvt_f64_([ui])32$', base)
        if m:
            return '{ const vec A = %s; EACH_LANE put64(v, %d, i, (double)%sA[i]); }' % (a[1].u(), d.i, '(int32_t)' if m[1] == 'i' else '')
        if base == 'v_cvt_f32_f64':
            return 'EACH_LANE v[%d][i] = bits_((float)get64(v, %d, i));' % (d.i, a[1].i)
        if base == 'v_fma_f64':
            assert a[2].kind == 'k'  # a number of 64 bits, of which the program holds the upper half
            return 'EACH_LANE put64(v, %d, i, fma(get64(v, %d, i), %s, get64(v, %d, i)));' % (d.i, a[1].i, repr(struct.unpack('<d', struct.pack('<Q', a[2].bits << 32))[0]), a[3].i)
        # numbers of 32 bits
        fset = lambda x: 'SET(v[%d], UI(%s));' % (d.i, 'FM(%s) * %s' % (x, {'mul:2': '2.0f', 'mul:4': '4.0f', 'div:2': '0.5f'}[om]) if om else x)
        om = 'mul:' + mods['mul'] if 'mul' in mods else 'div:' + mods['div'] if 'div' in mods else None
        m = re.match(r'v_(\w+)_f32$', base)
        if m and m[1] in F32_2:
            return '{ const vecf A = %s, B = %s; %s }' % (a[1].f(), a[2].f(), fset(F32_2[m[1]]))
        one = {'v_floor_f32': 'FLOOR(A)', 'v_rndne_f32': 'EVEN(A)', 'v_sqrt_f32': 'EACH(sqrtf, A)', 'v_rcp_f32': 'RCP(A)', 'v_exp_f32': 'EACH(exp2f, A)',
               'v_log_f32': 'EACH(log2f, A)', 'v_fract_f32': 'A - FLOOR(A)'}
        if base in one:
            return '{ const vecf A = %s; %s }' % (a[1].f(), fset(one[base]))
        if base in ('v_mad_f32', 'v_fma_f32', 'v_max3_f32', 'v_min3_f32', 'v_med3_f32'):
            x = {'mad': 'A * B + C', 'fma': 'FMA(A, B, C)', 'max3': 'MAXF(MAXF(A, B), C)', 'min3': 'MINF(MINF(A, B), C)', 'med3': 'MED3F(A, B, C)'}[base.split('_')[1]]
            return '{ const vecf A = %s, B = %s, C = %s; %s }' % (a[1].f(), a[2].f(), a[3].f(), fset(x))
        if base in ('v_mac_f32', 'v_fmac_f32'):
            return '{ const vecf A = %s, B = %s, C = FL(v[%d]); %s }' % (a[1].f(), a[2].f(), d.i, fset('A * B + C' if base == 'v_mac_f32' else 'FMA(A, B, C)'))
        if base in ('v_madmk_f32', 'v_fmamk_f32'):
            return '{ const vecf A = %s, B = %s, C = %s; %s }' % (a[1].f(), a[2].f(), a[3].f(), fset('A * B + C' if 'mad' in base else 'FMA(A, B, C)'))
        if base in ('v_madak_f32', 'v_fmaak_f32'):
            return '{ const vecf A = %s, B = %s, C = %s; %s }' % (a[1].f(), a[2].f(), a[3].f(), fset('A * B + C' if 'mad' in base else 'FMA(A, B, C)'))
        conv = {'v_cvt_f32_u32': 'UI(__builtin_convertvector(A, vecf))', 'v_cvt_f32_i32': 'UI(__builtin_convertvector(SI(A), vecf))'}
        if base in conv:
            return '{ const vec A = %s; SET(v[%d], %s); }' % (a[1].u(), d.i, conv[base])
        conv = {'v_cvt_i32_f32': 'TO_INT(A)', 'v_cvt_flr_i32_f32': 'TO_INT(FLOOR(A))', 'v_cvt_rpi_i32_f32': 'TO_INT(FLOOR(A + 0.5f))', 'v_cvt_u32_f32': 'TO_UINT(A)'}
        if base in conv:
            return '{ const vecf A = %s; SET(v[%d], %s); }' % (a[1].f(), d.i, conv[base])
        if base == 'v_cvt_pkrtz_f16_f32':
            return '{ const vecf A = %s, B = %s; SET(v[%d], HALF_RTZ(A) | HALF_RTZ(B) << 16); }' % (a[1].f(), a[2].f(), d.i)
        if base == 'v_cvt_f16_f32':
            return '{ const vecf A = %s; SET(v[%d], PUT_HALF(v[%d], TO_HALF(A), 0)); }' % (a[1].f(), d.i, d.i)
        if base == 'v_cvt_f32_f16':
            h = 1 if sel and sel[0] == 'WORD_1' else 0
            return '{ const vecf A = FROM_HALF(%s, %d); %s }' % (a[1].packed(), h, fset('A'))
        # half numbers
        if base == 'v_rcp_f16':
            h = 1 if sel and sel[0] == 'WORD_1' else 0
            x = 'TO_HALF(RCP(FROM_HALF(%s, %d)))' % (a[1].packed(), h)
            return store(x) if sel else 'SET(v[%d], PUT_HALF(v[%d], %s, 0));' % (d.i, d.i, x)
        os, oh = mods.get('op_sel', []), mods.get('op_sel_hi')
        nl, nh = mods.get('neg_lo', []), mods.get('neg_hi', [])
        at = lambda l, i, z=0: l[i] if l and i < len(l) else z
        if base.startswith('v_fma_mix'):
            x = []
            for i, q in enumerate(a[1:4]):
                half = at(oh, i, 0)
                if q.kind == 'k' and 'x' in q.text:  # the listing cuts a number of 32 bits off: the last word has all of it
                    q.bits = code[(o + n) // 4 - 1]
                y = 'FROM_HALF(%s, %d)' % (q.packed(), at(os, i)) if half else 'FL(%s)' % ('v[%d]' % q.i if q.kind == 'v' else 'ALL(%s)' % q.s32())
                y = 'ABSF(%s)' % y if q.abs else y
                x.append('NEGF(%s)' % y if q.neg else y)
            r = '{ const vecf A = %s, B = %s, C = %s; ' % tuple(x)
            if base == 'v_fma_mix_f32':
                return r + fset('FMA(A, B, C)') + ' }'
            return r + 'SET(v[%d], PUT_HALF(v[%d], TO_HALF(FMA(A, B, C)), %d)); }' % (d.i, d.i, base == 'v_fma_mixhi_f16')
        if base in ('v_add_nc_u16', 'v_sub_nc_i16', 'v_sub_nc_u16', 'v_med3_i16', 'v_pack_b32_f16', 'v_lshrrev_b16'):
            assert base == 'v_pack_b32_f16' or not any(q.neg or q.abs for q in a[1:]), t
            x = ['((%s >> %d & %s) ^ %s)' % (q.packed(), 16 * at(os, i), '0x7FFF' if q.abs else '0xFFFF', '0x8000' if q.neg else '0') for i, q in enumerate(a[1:])]
            if base == 'v_pack_b32_f16':
                return '{ const vec A = %s, B = %s; SET(v[%d], A | B << 16); }' % (*x, d.i)
            r = {'v_lshrrev': 'B >> (A & 15)', 'v_add': 'A + B', 'v_sub': 'A - B', 'v_med3': 'UI(MED3(SI(A << 16) >> 16, SI(B << 16) >> 16, SI(C << 16) >> 16))'}[base.rsplit('_', 2 if '_nc_' in base else 1)[0]]
            return '{ const vec %s; SET(v[%d], PUT_HALF(v[%d], %s, %d)); }' % (', '.join('%s = %s' % z for z in zip('ABC', x)), d.i, d.i, r, at(os, len(x)))
        if base.startswith('v_pk_'):
            q = a[1:]
            pk = {'fma': 'FMAH(A, B, C)', 'add': 'A + B', 'mul': 'A * B', 'max': 'MAXH(A, B)', 'min': 'MINH(A, B)', 'fmac': 'FMAH(A, B, C)'}[base.split('_')[2]]
            x = []
            for i, p_ in enumerate(q):
                lo, hi = at(os, i), at(oh, i, 1)
                y = p_.packed()
                assert not p_.neg and not p_.abs, t
                y = {(0, 1): '%s', (1, 0): 'SWAP(%s)', (0, 0): 'LOW2(%s)', (1, 1): 'HIGH2(%s)'}[(lo, hi)] % y
                sign = (0x8000 if at(nl, i) else 0) | (0x80000000 if at(nh, i) else 0)
                x.append('HL(%s ^ 0x%xu)' % (y, sign) if sign else 'HL(%s)' % y)
            if base == 'v_pk_add_u16':  # the sign bits count here too: they make a literal's -1
                return 'SET(v[%d], UI((vecs)(%s) + (vecs)(%s)));' % (d.i, *x)
            if base == 'v_pk_fmac_f16':
                x.append('HL(v[%d])' % d.i)
            if 'clamp' in mods:
                pk = 'MINH(MAXH(%s, HL(ALL(0u))), HL(ALL(0x3C003C00u)))' % pk
            return '{ const vech %s; SET(v[%d], UI(%s)); }' % (', '.join('%s = %s' % z for z in zip('ABC', x)), d.i, pk)
        m = re.match(r'v_(\w+)_f16$', base)
        if m:
            q, k = a[1:], m[1]
            x = {'fma': 'FMAH(A, B, C)', 'mul': 'A * B', 'add': 'A + B', 'sub': 'A - B', 'max': 'MAXH(A, B)', 'min': 'MINH(A, B)', 'fmamk': 'FMAH(A, B, C)', 'fmaak': 'FMAH(A, B, C)',
                 'max3': 'MAXH(MAXH(A, B), C)', 'min3': 'MINH(MINH(A, B), C)', 'med3': 'MED3H(A, B, C)'}[k]
            y = []
            for i, p_ in enumerate(q):
                z = p_.packed()
                z = 'HIGH2(%s)' % z if at(os, i) else z
                z = '(%s & 0x7FFF7FFFu)' % z if p_.abs else z
                z = '(%s ^ 0x80008000u)' % z if p_.neg else z
                y.append('HL(%s)' % z)
            hi = at(os, len(q))
            if 'clamp' in mods:
                x = 'MINH(MAXH(%s, HL(ALL(0u))), HL(ALL(0x3C003C00u)))' % x
            return '{ const vech %s; const vec R = UI(%s); SET(v[%d], PUT_HALF(v[%d], R, %d)); }' % (', '.join('%s = %s' % z for z in zip('ABC', y)), x, d.i, d.i, hi)
        raise SystemExit('%s: not known: %x: %s' % (name, o, t))

    body = [(o, line(o, *seen[o])) for o in order]
    for i, (o, c) in enumerate(body):
        out.append('%s    %s' % ('L%x:;\n' % o if o in labels else '', c))
        nxt = o + seen[o][1]
        ends = re.match(r's_(endpgm|branch|swappc|setpc|barrier)', seen[o][0])
        if not ends and (i + 1 == len(body) or body[i + 1][0] != nxt):
            out.append('    goto L%x;' % nxt)
    head = 'int %s(wave *w, int from)\n{\n    uint32_t *const s = w->s; vec *const v = w->v; const uint64_t code = w->code; uint32_t scc = w->scc; vec em = LANES(EXEC);\n    (void)code, (void)s;\n' % name
    head += '    switch (from) { %s }\n' % ' '.join('case %d: %s' % (x, 'goto L%x;' % x if x else 'break;') for x in stops)
    return head + '\n'.join(out) + '\n}\n', len(order)


def main():
    to, folders = sys.argv[1], sys.argv[2:]
    found = {}
    for folder in folders:
        mem = Memory(folder)
        found.update(shaders(folder, mem))  # the library is the same in each
    os.makedirs(to, exist_ok=True)
    note = '/* made by tests/qssr/gpu.py from a library of Sony\'s: never keep it */\n'
    for code, w32 in sorted(found.items()):  # a file each: they build side by side
        words = mem.words(code, 0x5000 // 4)
        text, _ = generate('sh_%x' % code, Listing(words, w32), w32, words)
        with open(os.path.join(to, 'sh_%x.c' % code), 'w') as f:
            f.write(note + '#define W32 %d\n#include "gpu_run.h"\n%s' % (w32, text))
    with open(os.path.join(to, 'main.c'), 'w') as f:
        f.write(note + '#define W32 0\n#include "gpu_run.h"\n' + ''.join('int sh_%x(wave *, int);\n' % c for c in sorted(found)))
        f.write('static const struct { uint64_t code; int (*run)(wave *, int); } k_shaders[] = {\n%s};\n#include "gpu_main.h"\n' % ''.join(
            '    {0x%xull, sh_%x},\n' % (c, c) for c in sorted(found)))
    print('gpu: %d shaders' % len(found))


main()
