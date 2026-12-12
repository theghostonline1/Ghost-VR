#!/usr/bin/env python3
"""32-bit wineopenxr.dll: OpenXR calls from a 32-bit game (WoW64) to PS5XR, which is x86-64.

A 32-bit OpenXR structure has 4-byte pointers; PS5XR reads the x86-64 layout. In WoW64 both live in one address
space below 4 GB, so a 32-bit pointer zero-extended is a good 64-bit one: only the structures' layout changes.
This reads the OpenXR registry (xr.xml, the version of PS5XR's headers) and writes pe/xr32.gen.c:

  struct XrFoo64      the x86-64 layout of each structure that holds a pointer (directly or in a member structure),
                      pointers as UINT64; structures without one have the same layout on both (checked, see below)
  in_XrFoo / out_XrFoo  32-bit -> 64-bit before a call (next chains by type, arrays by their len), and the values back
  conv_xrFoo(fn, a)   one command: its 32-bit arguments (a[], pointers zero-extended), converted, PS5XR called through
                      xr32_native(fn, args), the outputs converted back
  x32_xrFoo(...)      the command as the 32-bit loader calls it (stdcall), packing its arguments for conv_xrFoo

and test/xr32_layout.gen.c, compiled for x86-64 (build_pe32.sh): each XrFoo64 has the offsets and size of the real
XrFoo there, and each structure taken as layout-equal has the same size and offsets in an i386 and an x86-64 build.

Scope: OpenXR 1.0 and 1.1 and the extensions PS5XR offers (xr_instance.c kExtensions) except XR_EXT_debug_utils
(a callback PS5XR would call into 32-bit code) and XR_KHR_convert_timespec_time (Linux). A command whose arguments
can't be converted (a function pointer, a float by value, a Vulkan object handed back) is left out: the 32-bit
GetInstanceProcAddr then says unsupported, unless wineopenxr.c handles it itself.

  gen_xr32.py <xr.xml> <pe/xr32.gen.c> <test/xr32_layout.gen.c>
"""
import sys
import xml.etree.ElementTree as ET

EXTENSIONS = [
    'XR_KHR_vulkan_enable', 'XR_KHR_vulkan_enable2', 'XR_EXT_local_floor', 'XR_FB_display_refresh_rate',
    'XR_EXT_palm_pose', 'XR_EXT_eye_gaze_interaction', 'XR_EXT_hand_tracking', 'XR_KHR_composition_layer_cylinder',
    'XR_KHR_composition_layer_color_scale_bias', 'XR_META_performance_metrics',
    # handled by wineopenxr.c on top of PS5XR's Vulkan: their structures never reach PS5XR
    'XR_KHR_D3D11_enable', 'XR_KHR_D3D12_enable', 'XR_KHR_win32_convert_performance_counter_time',
]
PE_ONLY_EXTENSIONS = {'XR_KHR_D3D11_enable', 'XR_KHR_D3D12_enable', 'XR_KHR_win32_convert_performance_counter_time'}
VK_DISPATCHABLE = {'VkInstance', 'VkPhysicalDevice', 'VkDevice', 'VkQueue', 'VkCommandBuffer'}
PTR_SIZED = {'size_t', 'uintptr_t', 'intptr_t', 'HDC', 'HGLRC', 'HWND', 'HANDLE', 'HMODULE', 'HINSTANCE'}
# the command's float-by-value argument travels in xmm0 (WXR_CALL_HF): wineopenxr.c has it
FLOAT_TYPES = {'float', 'double'}


def text(e):
    return ''.join(e.itertext()).strip()


class Member:
    def __init__(self, e):
        self.name = e.find('name').text
        self.type = e.find('type').text
        full = text(e)
        decl = full[:full.rfind(self.name)]
        self.const = decl.strip().startswith('const')
        self.ptr = decl.count('*')
        self.len = e.get('len')
        rest = full[full.rfind(self.name) + len(self.name):].strip()
        self.array = rest[1:-1] if rest.startswith('[') else None   # fixed array size (a number or an enum)


def main(xml_path, out_c, out_layout):
    root = ET.parse(xml_path).getroot()
    structs, handles, funcptrs, parent_of, children = {}, set(), set(), {}, {}
    type_value = {}
    for t in [t for ts in root.findall('types') for t in ts]:
        cat = t.get('category')
        name = t.get('name') or (t.find('name').text if t.find('name') is not None else None)
        if cat == 'struct':
            structs[name] = [Member(m) for m in t.findall('member')]
            if t.get('parentstruct'):
                parent_of[name] = t.get('parentstruct')
                children.setdefault(t.get('parentstruct'), []).append(name)
            first = t.find('member')
            if first is not None and first.get('values'):
                type_value[name] = first.get('values')
        elif cat == 'handle':
            handles.add(name)
        elif cat == 'funcpointer':
            funcptrs.add(name)

    commands = {}
    aliases = {}
    for c in root.iter('command'):
        proto = c.find('proto')
        if proto is None:
            if c.get('alias'):
                aliases[c.get('name')] = c.get('alias')
            continue
        commands[proto.find('name').text] = [Member(p) for p in c.findall('param')]
    for name, target in aliases.items():
        commands[name] = commands[target]

    want_types, want_cmds = set(), []
    def take(req, ext):
        for r in req.findall('require'):
            for t in r.findall('type'):
                want_types.add(t.get('name'))
            for c in r.findall('command'):
                if c.get('name') not in [w for w, _ in want_cmds]:
                    want_cmds.append((c.get('name'), ext))
    for f in root.findall('feature'):
        if f.get('name') in ('XR_VERSION_1_0', 'XR_VERSION_1_1'):
            take(f, None)
    for e in root.iter('extension'):
        if e.get('name') in EXTENSIONS:
            take(e, e.get('name'))

    # the structures reachable from those types and commands
    seen = set()
    def reach(name):
        if name in seen or name not in structs:
            return
        seen.add(name)
        for m in structs[name]:
            reach(m.type)
        for ch in children.get(name, []):
            if ch in want_types:   # a derived type of an extension in scope (not OpenGL's swapchain image ...)
                reach(ch)
    for t in list(want_types) + ['XrBaseInStructure', 'XrBaseOutStructure', 'XrEventDataBuffer']:
        reach(t)
    for name, _ in want_cmds:
        for p in commands.get(name, []):
            reach(p.type)
    # chained structures of the extensions in scope (structextends) are in want_types already
    order = []
    done = set()
    def visit(name):
        if name in done or name not in seen:
            return
        done.add(name)
        for m in structs[name]:
            if m.ptr == 0:
                visit(m.type)
        order.append(name)
    for name in sorted(seen):
        visit(name)

    # which need a 64-bit mirror, which can't be converted
    needs, bad = {}, {}
    def classify(name, stack=()):
        if name in needs:
            return
        n, why = False, None
        for m in structs[name]:
            if m.type in funcptrs or m.type in PTR_SIZED:
                n, why = True, why or f'{m.name}: {m.type}'
            elif m.type in VK_DISPATCHABLE:
                n = True
                if m.ptr:
                    why = why or f'{m.name}: {m.type}*'
            elif m.ptr:
                n = True
                if m.name != 'next' and m.type in structs and m.ptr == 1:
                    classify(m.type)
                    if bad.get(m.type):
                        why = why or f'{m.name}: {bad[m.type]}'
                elif m.type not in structs and m.type not in ('char', 'void', 'float', 'uint8_t', 'uint16_t', 'uint32_t',
                                                               'int32_t', 'uint64_t', 'int64_t', 'int16_t') \
                        and not m.type.startswith('Xr') and m.type not in handles:
                    why = why or f'{m.name}: {m.type}* (not an OpenXR type)'
            elif m.type in structs:
                classify(m.type)
                n = n or needs[m.type]
                if bad.get(m.type):
                    why = why or f'{m.name}: {bad[m.type]}'
        needs[name] = n
        bad[name] = why
    for name in order:
        classify(name)

    out = []
    w = out.append
    w('/* Generated by gen_xr32.py from xr.xml: do not edit. 32-bit OpenXR -> PS5XR (x86-64). */')
    w('static void *xr32_alloc(xr32_arena *a, size_t size);')
    w('static UINT64 xr32_vk_native(UINT64 client);   /* a winevulkan client handle -> the host one (wineopenxr.c) */')
    w('static void xr32_dropped(XrStructureType type); /* a chained structure we can not convert, logged once */')
    w('#define U64(p) ((UINT64)(ULONG_PTR)(p))')
    w('#define PTR(v) ((void *)(ULONG_PTR)(v))')
    w('')

    def mtype(m):
        """the member's type in a 64-bit mirror"""
        if m.ptr or m.type in funcptrs or m.type in PTR_SIZED or m.type in VK_DISPATCHABLE:
            return 'UINT64'
        if m.type in structs and needs[m.type]:
            return f'struct {m.type}64'
        return m.type

    mirrored = [s for s in order if needs[s]]
    for s in mirrored:
        w(f'struct {s}64 {{')
        for m in structs[s]:
            arr = f'[{m.array}]' if m.array else ''
            w(f'    {mtype(m)} {m.name}{arr};')
        w('};')
    w('')

    # converters
    convertible = [s for s in mirrored if not bad[s]]
    for s in convertible:
        w(f'static struct {s}64 *in_{s}(xr32_arena *a, const {s} *s, struct {s}64 *d);')
        w(f'static void out_{s}(const struct {s}64 *s, {s} *d);')
    w('static UINT64 in_chain(xr32_arena *a, const void *next);')
    w('static void out_chain(const void *next64, void *next32);')
    w('static UINT64 in_any(xr32_arena *a, const void *p);')
    w('static size_t size64_of(XrStructureType type);')
    w('static size_t size32_of(XrStructureType type);')
    w('static void out_any(const void *p64, void *p32);')
    w('')

    def count_expr(length, base):
        first = length.split(',')[0]
        return f'{base}{first}' if first not in ('null-terminated',) else None

    for s in convertible:
        w(f'static struct {s}64 *in_{s}(xr32_arena *a, const {s} *s, struct {s}64 *d)')
        w('{')
        w(f'    if (!d) d = xr32_alloc(a, sizeof *d);')
        for m in structs[s]:
            n = m.name
            if m.name == 'next' and m.ptr == 1:
                w(f'    d->next = in_chain(a, s->next);')
            elif m.type in VK_DISPATCHABLE and not m.ptr:
                w(f'    d->{n} = xr32_vk_native(U64(s->{n}));')
            elif m.array:
                if m.type in structs and needs[m.type]:
                    w(f'    for (unsigned i = 0; i < {m.array}; i++) in_{m.type}(a, &s->{n}[i], &d->{n}[i]);')
                else:
                    w(f'    memcpy(d->{n}, s->{n}, sizeof d->{n});')
            elif m.ptr == 0 and m.type in structs and needs[m.type]:
                w(f'    in_{m.type}(a, &s->{n}, &d->{n});')
            elif m.ptr == 0:
                w(f'    d->{n} = s->{n};')
            elif m.ptr == 2 and m.type == 'char' and m.len:
                cnt = count_expr(m.len, 's->')
                w(f'    if (s->{n}) {{ UINT64 *v = xr32_alloc(a, sizeof *v * ({cnt} + 1)); for (unsigned i = 0; i < {cnt}; i++) v[i] = U64(s->{n}[i]); d->{n} = U64(v); }} else d->{n} = 0;')
            elif m.ptr == 2 and m.type in structs and m.len:
                cnt = count_expr(m.len, 's->')
                w(f'    if (s->{n}) {{ UINT64 *v = xr32_alloc(a, sizeof *v * ({cnt} + 1)); for (unsigned i = 0; i < {cnt}; i++) v[i] = s->{n}[i] ? in_any(a, s->{n}[i]) : 0; d->{n} = U64(v); }} else d->{n} = 0;')
            elif m.ptr == 1 and m.type in structs and needs[m.type] and children.get(m.type) and not m.len:
                w(f'    d->{n} = s->{n} ? in_any(a, s->{n}) : 0;')
            elif m.ptr == 1 and m.type in structs and needs[m.type]:
                cnt = count_expr(m.len, 's->') if m.len else '1'
                w(f'    if (s->{n}) {{ struct {m.type}64 *v = xr32_alloc(a, sizeof *v * ({cnt})); for (unsigned i = 0; i < {cnt}; i++) in_{m.type}(a, &s->{n}[i], &v[i]); d->{n} = U64(v); }} else d->{n} = 0;')
            else:
                # strings, buffers and arrays of plain values: the same bytes, read where they are
                w(f'    d->{n} = U64(s->{n});')
        w('    return d;')
        w('}')
        w(f'static void out_{s}(const struct {s}64 *s, {s} *d)')
        w('{')
        for m in structs[s]:
            n = m.name
            if m.name in ('type',):
                continue
            if m.name == 'next' and m.ptr == 1:
                w(f'    out_chain(PTR(s->next), (void *)d->next);')
            elif m.type in VK_DISPATCHABLE:
                continue   # handed in, never back
            elif m.array:
                if m.type in structs and needs[m.type]:
                    w(f'    for (unsigned i = 0; i < {m.array}; i++) out_{m.type}(&s->{n}[i], &d->{n}[i]);')
                else:
                    w(f'    memcpy(d->{n}, s->{n}, sizeof d->{n});')
            elif m.ptr == 0 and m.type in structs and needs[m.type]:
                w(f'    out_{m.type}(&s->{n}, &d->{n});')
            elif m.ptr == 0:
                w(f'    d->{n} = s->{n};')
            elif m.ptr == 1 and not m.const and m.type in structs and needs[m.type] and m.len:
                cnt = count_expr(m.len, 'd->')
                w(f'    if (d->{n}) for (unsigned i = 0; i < {cnt}; i++) out_{m.type}(&((const struct {m.type}64 *)PTR(s->{n}))[i], &d->{n}[i]);')
            # other pointers: the 32-bit structure keeps its own
        w('}')
    # chains and base headers, by type
    typed = [s for s in convertible if s in type_value]
    w('static UINT64 in_any(xr32_arena *a, const void *p)')
    w('{')
    w('    switch (((const XrBaseInStructure *)p)->type) {')
    for s in typed:
        w(f'    case {type_value[s]}: return U64(in_{s}(a, p, NULL));')
    w('    default: xr32_dropped(((const XrBaseInStructure *)p)->type); return 0;')
    w('    }')
    w('}')
    w('static size_t size64_of(XrStructureType type)')
    w('{')
    w('    switch (type) {')
    for s in typed:
        w(f'    case {type_value[s]}: return sizeof(struct {s}64);')
    w('    default: return 0;')
    w('    }')
    w('}')
    w('static size_t size32_of(XrStructureType type)')
    w('{')
    w('    switch (type) {')
    for s in typed:
        w(f'    case {type_value[s]}: return sizeof({s});')
    w('    default: return 0;')
    w('    }')
    w('}')
    w('static void out_any(const void *p64, void *p32)')
    w('{')
    w('    switch (((const XrBaseInStructure *)p64)->type) {')
    for s in typed:
        w(f'    case {type_value[s]}: out_{s}(p64, p32); break;')
    w('    default: break;')
    w('    }')
    w('}')
    w('static void *xr32_in_derived(xr32_arena *a, const void *p32, unsigned n)')
    w('{')
    w('    XrStructureType t = ((const XrBaseInStructure *)p32)->type;')
    w('    size_t s32 = size32_of(t), s64 = size64_of(t);')
    w('    char *v;')
    w('    if (!s32 || !s64) { xr32_dropped(t); return NULL; }')
    w('    v = xr32_alloc(a, s64 * n);')
    w('    for (unsigned i = 0; i < n; i++) memcpy(v + i * s64, PTR(in_any(a, (const char *)p32 + i * s32)), s64);')
    w('    return v;')
    w('}')
    w('static void xr32_out_derived(const void *p64, void *p32, unsigned n)')
    w('{')
    w('    XrStructureType t = ((const XrBaseInStructure *)p32)->type;')
    w('    size_t s32 = size32_of(t), s64 = size64_of(t);')
    w('    for (unsigned i = 0; i < n; i++) out_any((const char *)p64 + i * s64, (char *)p32 + i * s32);')
    w('}')
    w('static UINT64 in_chain(xr32_arena *a, const void *next)')
    w('{')
    w('    UINT64 head = 0, *link = &head;')
    w('    for (const XrBaseInStructure *n = next; n; n = n->next) {')
    w('        UINT64 c = in_any(a, n);')
    w('        if (!c) continue;')
    w('        *link = c;')
    w('        link = &((struct XrBaseInStructure64 *)PTR(c))->next;')
    w('    }')
    w('    return head;')
    w('}')
    w('static void out_chain(const void *next64, void *next32)')
    w('{')
    w('    const struct XrBaseInStructure64 *n64 = next64;')
    w('    for (XrBaseOutStructure *n = next32; n && n64; n = n->next) {')
    w('        if (!size32_of(n->type)) continue;   /* left out going in */')
    w('        out_any(n64, n);')
    w('        n64 = PTR(n64->next);')
    w('    }')
    w('}')
    w('')

    # commands
    gen_cmds, skipped = [], []
    for name, ext in want_cmds:
        if ext in PE_ONLY_EXTENSIONS:
            continue
        params = commands[name]
        why = None
        if len(params) > 8:
            why = 'more than eight arguments'
        for p in params:
            if p.type in FLOAT_TYPES and not p.ptr:
                why = why or f'{p.name}: a float by value'
            elif p.type in funcptrs or p.type in PTR_SIZED:
                why = why or f'{p.name}: {p.type}'
            elif p.type in VK_DISPATCHABLE and p.ptr:
                why = why or f'{p.name}: {p.type}* handed back'
            elif p.type in structs and p.ptr and bad.get(p.type):
                why = why or f'{p.name}: {bad[p.type]}'
            elif p.ptr and p.type not in structs and p.type not in handles and not p.type.startswith('Xr') \
                    and p.type not in ('char', 'void', 'uint32_t', 'int64_t', 'uint64_t', 'float', 'int32_t'):
                why = why or f'{p.name}: {p.type}*'
        if why:
            skipped.append((name, why))
            continue
        gen_cmds.append(name)
        decl = ', '.join(f"{'const ' if p.const else ''}{p.type}{'*' * p.ptr if not p.array else ' *'} {p.name}" for p in params)
        w(f'static XrResult conv_{name}(UINT64 fn, const UINT64 *a)')
        w('{')
        w('    xr32_arena *ar = xr32_arena_get();')
        w('    UINT64 b[8] = {0};')
        w('    XrResult r;')
        for i, p in enumerate(params):
            t = f"{'const ' if p.const else ''}{p.type}{'*' * p.ptr}" if not p.array else f"{p.type} *"
            if p.ptr or p.array:
                w(f'    {t} {p.name} = PTR(a[{i}]);')
            else:
                w(f'    {p.type} {p.name} = ({p.type})a[{i}];')
        posts = []
        for i, p in enumerate(params):
            n = p.name
            if p.ptr == 1 and p.type in structs and needs[p.type]:
                if children.get(p.type) and p.len:
                    # an array of a derived type (xrEnumerateSwapchainImages): its first element names it
                    cnt = p.len.split(',')[0]
                    w(f'    b[{i}] = {n} && {cnt} ? U64(xr32_in_derived(ar, {n}, {cnt})) : 0;')
                    w(f'    if ({n} && {cnt} && !b[{i}]) {{ xr32_arena_put(ar); return XR_ERROR_VALIDATION_FAILURE; }}')
                    if not p.const:
                        oc = next((q.name for q in params if q.ptr == 1 and q.type == 'uint32_t' and q.name.endswith('CountOutput')), None)
                        lim = f'{cnt} < *{oc} ? {cnt} : *{oc}' if oc else cnt
                        posts.append(f'    if (XR_SUCCEEDED(r) && {n} && b[{i}]) xr32_out_derived(PTR(b[{i}]), {n}, {lim});')
                elif children.get(p.type) and p.type == 'XrEventDataBaseHeader':
                    w(f'    b[{i}] = {n} ? in_any(ar, {n}) : 0;')
                elif p.type == 'XrEventDataBuffer':
                    w(f'    b[{i}] = 0;')
                    w(f'    if ({n}) {{ struct XrEventDataBuffer64 *e = xr32_alloc(ar, sizeof *e); e->type = {n}->type; e->next = 0; b[{i}] = U64(e); }}')
                    posts.append(f'    if (r == XR_SUCCESS && {n}) xr32_event_out(PTR(b[{i}]), {n});')
                elif children.get(p.type):
                    w(f'    b[{i}] = {n} ? in_any(ar, {n}) : 0;')
                    if not p.const:
                        posts.append(f'    if (XR_SUCCEEDED(r) && {n} && b[{i}]) out_any(PTR(b[{i}]), {n});')
                elif p.len:
                    cnt = p.len.split(',')[0]
                    w(f'    b[{i}] = 0;')
                    w(f'    if ({n} && {cnt}) {{ struct {p.type}64 *v = xr32_alloc(ar, sizeof *v * {cnt}); for (unsigned i = 0; i < {cnt}; i++) in_{p.type}(ar, &{n}[i], &v[i]); b[{i}] = U64(v); }}')
                    if not p.const:
                        out_count = None
                        for q in params:
                            if q.ptr == 1 and q.type == 'uint32_t' and q.name.endswith('CountOutput'):
                                out_count = q.name
                        lim = f'i < {cnt}' + (f' && i < *{out_count}' if out_count else '')
                        posts.append(f'    if (XR_SUCCEEDED(r) && {n} && b[{i}]) for (unsigned i = 0; {lim}; i++) out_{p.type}(&((struct {p.type}64 *)PTR(b[{i}]))[i], &{n}[i]);')
                else:
                    w(f'    b[{i}] = {n} ? U64(in_{p.type}(ar, {n}, NULL)) : 0;')
                    if not p.const:
                        posts.append(f'    if (XR_SUCCEEDED(r) && {n}) out_{p.type}(PTR(b[{i}]), {n});')
            elif p.ptr or p.array:
                w(f'    b[{i}] = U64({n});')
            elif p.type in VK_DISPATCHABLE:
                w(f'    b[{i}] = xr32_vk_native(U64({n}));')
            else:
                w(f'    b[{i}] = (UINT64){n};')
        w('    r = xr32_native(fn, b);')
        for line in posts:
            w(line)
        for p in params:
            w(f'    (void){p.name};')
        w('    xr32_arena_put(ar);')
        w('    return r;')
        w('}')
        w(f'static XrResult XRAPI_CALL x32_{name}({decl})')
        w('{')
        packs = ', '.join(f'U64({p.name})' if (p.ptr or p.array or p.type in VK_DISPATCHABLE) else f'(UINT64){p.name}' for p in params)
        w(f'    UINT64 a[8] = {{{packs}}};')
        w(f'    return conv_{name}(xr32_native_proc({gen_cmds.index(name)}, "{name}"), a);')
        w('}')
    w('')
    w(f'enum {{ XR32_COMMANDS = {len(gen_cmds)} }};')
    w('static const struct { const char *name; PFN_xrVoidFunction thunk; XrResult (*conv)(UINT64, const UINT64 *); } xr32_commands[] = {')
    for name in gen_cmds:
        w(f'    {{"{name}", (PFN_xrVoidFunction)x32_{name}, conv_{name}}},')
    w('};')
    for name, why in skipped:
        w(f'/* left out: {name} ({why}) */')
    open(out_c, 'w').write('\n'.join(out) + '\n')

    # layout checks: each mirror against the real x86-64 structure; each plain one alike on i386 and x86-64
    lay = ['/* Generated by gen_xr32.py: see build_pe32.sh. */', '#include <stddef.h>']
    lay.append('#ifdef XR32_MIRRORS   /* x86-64: the mirrors are the real layout */')
    lay.append('#define C(x) _Static_assert(x, #x);')
    for s in mirrored:
        lay.append(f'C(sizeof(struct {s}64) == sizeof({s}))')
        for m in structs[s]:
            lay.append(f'C(offsetof(struct {s}64, {m.name}) == offsetof({s}, {m.name}))')
    lay.append('#else   /* both: every plain structure\'s size and offsets as symbols, compared by build_pe32.sh */')
    for s in order:
        if needs[s]:
            continue
        lay.append(f'char xr32_size_{s}[sizeof({s})];')
        for m in structs[s]:
            lay.append(f'char xr32_off_{s}__{m.name}[offsetof({s}, {m.name}) + 1];')
    lay.append('#endif')
    open(out_layout, 'w').write('\n'.join(lay) + '\n')
    print(f'xr32: {len(mirrored)} mirrored structures ({len(convertible)} convertible), {len(order) - len(mirrored)} plain, '
          f'{len(gen_cmds)} commands, {len(skipped)} left out', file=sys.stderr)
    for name, why in skipped:
        print(f'  left out {name}: {why}', file=sys.stderr)


if __name__ == '__main__':
    main(*sys.argv[1:4])
