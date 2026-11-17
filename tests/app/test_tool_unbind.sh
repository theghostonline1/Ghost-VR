#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# gv-tool's unbind and api: unwrapping a player's own SteamStub-wrapped program (Steam's DRM). The
# samples follow the real SteamStub v3.1 x64 layout as Steamless reads it, not the unpacker's own idea:
# the code section's plain bytes P are AES-256-CBC encrypted to C, the header keeps C's first block (the
# stolen 16 bytes), the section holds C[16:] plus one more block, and the plain section is the first
# SizeOfRawData bytes of decrypt(stolen + section); no section moves. Also: a .bind section whose entry
# point is already the program's own (RE2 and Stray as Steam ships them, 11-17) is left alone and not
# called SteamStub; the TLS-callback form is named but not unwrapped; NoEncryption only restores the
# entry point.
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo=$(cd -- "$here/../.." && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/gv-unbind.XXXXXX")
trap 'rm -rf "$work"' EXIT
"$repo/engine/build_tool.sh" mac >/dev/null && cp "$repo/engine/out/gv-tool" "$work/gv-tool"

python3 -I - "$work" <<'PY'
import struct, sys

# --- tiny AES-256 (encrypt block + CBC encrypt), for building the sample only ---
sbox=[0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,
0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,
0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,
0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,
0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,
0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,
0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,
0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,
0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,
0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,
0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,
0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,
0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,
0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16]
rcon=[0x8d,0x01,0x02,0x04,0x08,0x10,0x20,0x40,0x80,0x1b,0x36]
def xtime(a): a<<=1; return (a^0x1b)&0xff if a&0x100 else a&0xff
def mul(a,b):
    r=0
    for _ in range(8):
        if b&1: r^=a
        hi=a&0x80; a=(a<<1)&0xff
        if hi: a^=0x1b
        b>>=1
    return r
def expand(key):
    w=list(key); Nk=8; Nr=14
    for i in range(Nk,4*(Nr+1)):
        t=w[(i-1)*4:(i-1)*4+4]
        if i%Nk==0:
            t=t[1:]+t[:1]; t=[sbox[x] for x in t]; t[0]^=rcon[i//Nk]
        elif i%Nk==4:
            t=[sbox[x] for x in t]
        w+= [w[(i-Nk)*4+j]^t[j] for j in range(4)]
    return w
def enc_block(exp, s):
    s=list(s)
    def ark(r):
        for i in range(16): s[i]^=exp[r*16+i]
    ark(0)
    for rnd in range(1,14):
        s=[sbox[x] for x in s]
        s=[s[0],s[5],s[10],s[15], s[4],s[9],s[14],s[3], s[8],s[13],s[2],s[7], s[12],s[1],s[6],s[11]]
        ns=[]
        for c in range(4):
            a=s[c*4:c*4+4]
            ns+=[mul(a[0],2)^mul(a[1],3)^a[2]^a[3],
                 a[0]^mul(a[1],2)^mul(a[2],3)^a[3],
                 a[0]^a[1]^mul(a[2],2)^mul(a[3],3),
                 mul(a[0],3)^a[1]^a[2]^mul(a[3],2)]
        s=ns; ark(rnd)
    s=[sbox[x] for x in s]
    s=[s[0],s[5],s[10],s[15], s[4],s[9],s[14],s[3], s[8],s[13],s[2],s[7], s[12],s[1],s[6],s[11]]
    ark(14)
    return bytes(s)
def cbc_encrypt(key, iv, data):
    exp=expand(key); prev=list(iv); out=bytearray()
    for o in range(0,len(data),16):
        blk=[data[o+i]^prev[i] for i in range(16)]
        c=enc_block(exp,blk); out+=c; prev=list(c)
    return bytes(out)

def steam_xor_encode(buf, seed):
    out=bytearray(buf); struct.pack_into('<I',out,0,seed); key=seed
    for x in range(4,len(out)-3,4):
        plain=struct.unpack_from('<I',out,x)[0]; enc=plain^key
        struct.pack_into('<I',out,x,enc); key=enc
    return bytes(out)

def build(path, app_id, flags=0, active=True, tls=False):
    PE=0x80; SECT=PE+24+240
    FA=0x200
    text_raw=0x200; text_rva=0x1000; text_vsz=0x200
    rdata_raw=0x200; rdata_rva=0x2000; rdata_vsz=0x200
    bind_raw=0x400; bind_rva=0x3000; bind_vsz=0x400
    text_ptr=0x400; rdata_ptr=text_ptr+text_raw; bind_ptr=rdata_ptr+rdata_raw
    cert=b'CERTIFICATE-OVERLAY'*8
    total=bind_ptr+bind_raw
    img=bytearray(total)
    img[0:2]=b'MZ'; struct.pack_into('<I',img,0x3c,PE); img[PE:PE+4]=b'PE\0\0'
    struct.pack_into('<H',img,PE+4,0x8664)
    struct.pack_into('<H',img,PE+6,3)      # nsect
    struct.pack_into('<H',img,PE+20,240)   # SizeOfOptionalHeader
    struct.pack_into('<H',img,PE+24,0x20b) # PE32+
    struct.pack_into('<Q',img,PE+24+24,0x140000000)  # ImageBase
    struct.pack_into('<I',img,PE+24+36,FA)
    struct.pack_into('<I',img,PE+24+64,0x12345678)   # CheckSum
    oep=text_rva+0x40
    stub_ep=bind_rva+0xF0
    struct.pack_into('<I',img,PE+24+16,stub_ep if active and not tls else oep)
    # security directory: a file offset past the sections, which must stay true
    struct.pack_into('<II',img,PE+24+112+4*8,total,len(cert))
    secs=[(b'.text',text_vsz,text_rva,text_raw,text_ptr),
          (b'.rdata',rdata_vsz,rdata_rva,rdata_raw,rdata_ptr),
          (b'.bind',bind_vsz,bind_rva,bind_raw,bind_ptr)]
    for i,(n,vsz,va,raw,ptr) in enumerate(secs):
        off=SECT+i*40; img[off:off+8]=n.ljust(8,b'\0')
        struct.pack_into('<IIII',img,off+8,vsz,va,raw,ptr)
    code=bytes((0xC0+i*7)&0xff for i in range(text_raw))
    rdata=bytes((0x31+i*3)&0xff for i in range(rdata_raw))
    img[rdata_ptr:rdata_ptr+rdata_raw]=rdata
    key=bytes((0x10+i)&0xff for i in range(32))
    real_iv=bytes((0xA0+i)&0xff for i in range(16))
    if flags & 4:
        img[text_ptr:text_ptr+text_raw]=code; stolen=bytes(16)
    else:
        enc=cbc_encrypt(key, real_iv, code)               # C, the same size as P
        stolen=enc[:16]
        img[text_ptr:text_ptr+text_raw]=enc[16:]+bytes((0x99+i)&0xff for i in range(16))
    stored_iv=enc_block(expand(key), real_iv)     # ECB_enc(real_iv) so the unpacker's ECB_dec rebuilds it
    hdr=bytearray(0xF0)
    struct.pack_into('<I',hdr,4,0xC0DEC0DF)       # signature
    struct.pack_into('<Q',hdr,8,0x140000000)
    struct.pack_into('<Q',hdr,16,stub_ep)
    struct.pack_into('<I',hdr,44,0x10)            # payload size
    struct.pack_into('<I',hdr,56,app_id)
    struct.pack_into('<I',hdr,60,flags)
    struct.pack_into('<Q',hdr,32,oep)             # OriginalEntryPoint
    struct.pack_into('<Q',hdr,72,text_rva)        # CodeSectionVirtualAddress
    struct.pack_into('<Q',hdr,80,text_raw)        # CodeSectionRawSize
    hdr[88:120]=key; hdr[120:136]=stored_iv; hdr[136:152]=stolen
    hdr=steam_xor_encode(hdr, 0xDEADBEEF)
    img[bind_ptr:bind_ptr+0xF0]=hdr
    if tls:
        # a TLS directory in .rdata whose callback list starts with the stub in .bind
        tls_rva=rdata_rva+0x100; list_rva=rdata_rva+0x140
        struct.pack_into('<II',img,PE+24+112+9*8,tls_rva,0x28)
        struct.pack_into('<Q',img,rdata_ptr+0x100+24,0x140000000+list_rva)
        struct.pack_into('<Q',img,rdata_ptr+0x140,0x140000000+stub_ep)
    open(path,'wb').write(bytes(img)+cert)
    return code

w=sys.argv[1]
open(w+'/expected.bin','wb').write(build(w+'/wrapped.exe', 620980))
build(w+'/clear.exe', 450390, flags=4)
build(w+'/inactive.exe', 883710, active=False)
build(w+'/tls.exe', 1332010, tls=True)
# a plain PE with no .bind
plain=bytearray(0x400); plain[0:2]=b'MZ'; struct.pack_into('<I',plain,0x3c,0x80)
plain[0x80:0x84]=b'PE\0\0'; struct.pack_into('<H',plain,0x84,0x8664)
struct.pack_into('<H',plain,0x86,1); struct.pack_into('<H',plain,0x80+20,240); struct.pack_into('<H',plain,0x80+24,0x20b)
off=0x80+24+240; plain[off:off+8]=b'.text\0\0\0'; struct.pack_into('<IIII',plain,off+8,0x100,0x1000,0x100,0x200)
open(w+'/plain.exe','wb').write(plain)
open(w+'/not.exe','wb').write(b'not a program'*100)
PY

run() { printf 'GVT1\nunbind\npath=%s\n\n' "$1" | "$work/gv-tool" || true; }
api() { printf 'GVT1\napi\npath=%s\n\n' "$1" | "$work/gv-tool" || true; }
check() { [[ $2 == *"$3"* ]] && echo "ok   $1" || { echo "FAIL $1: $2"; exit 1; }; }
same() { cmp -s "$work/$1" "$work/$1.copy" && [[ ! -e "$work/$1.ghostvr-orig" ]] && echo "ok   $1 left as it was" || { echo "FAIL $1 changed"; exit 1; }; }
for f in wrapped inactive tls plain; do cp "$work/$f.exe" "$work/$f.exe.copy"; done

check 'api: wrapped = steamstub, with its app id' "$(api "$work/wrapped.exe")" '"steamstub":true,"bind":true,"stub":"entry","stub_appid":620980'
check 'api: .bind with the program starting at its own entry point is not steamstub' "$(api "$work/inactive.exe")" '"steamstub":false,"bind":true,"stub":"none"'
check 'api: the TLS-callback form is steamstub' "$(api "$work/tls.exe")" '"steamstub":true,"bind":true,"stub":"tls"'
check 'api: plain' "$(api "$work/plain.exe")" '"steamstub":false,"bind":false'

check 'wrapped.exe stripped, app id, decrypted' "$(run "$work/wrapped.exe")" '"stripped":true,"appid":620980,"decrypted":true'
cmp -s "$work/wrapped.exe.ghostvr-orig" "$work/wrapped.exe.copy" && echo "ok   original kept whole" || { echo "FAIL: .ghostvr-orig missing or changed"; exit 1; }
[[ ! -e "$work/wrapped.exe.ghostvr-new" ]] || { echo "FAIL: temp file left"; exit 1; }
check 'clear.exe (NoEncryption) stripped' "$(run "$work/clear.exe")" '"stripped":true,"appid":450390,"decrypted":false'
check 'inactive.exe not stripped' "$(run "$work/inactive.exe")" 'starts at its own entry point'
same inactive.exe
check 'tls.exe not stripped' "$(run "$work/tls.exe")" 'TLS callback'
same tls.exe
check 'an unwrapped program is no longer steamstub' "$(api "$work/wrapped.exe")" '"steamstub":false,"bind":false'

python3 -I - "$work" <<'PY'
import struct, sys
w=sys.argv[1]
def parse(b):
    p=struct.unpack_from('<I',b,0x3c)[0]; n=struct.unpack_from('<H',b,p+6)[0]
    tbl=p+24+struct.unpack_from('<H',b,p+20)[0]
    return p,{b[tbl+i*40:tbl+i*40+8].rstrip(b'\0').decode('latin1'):struct.unpack_from('<IIII',b,tbl+i*40+8) for i in range(n)}
for name, exp in (('wrapped', open(w+'/expected.bin','rb').read()), ('clear', None)):
    new=open(w+f'/{name}.exe','rb').read()
    old=open(w+f'/{name}.exe.ghostvr-orig','rb').read()
    p,secs=parse(new); _,before=parse(old)
    assert '.bind' not in secs, f"FAIL {name}: .bind still present"
    assert struct.unpack_from('<I',new,p+24+16)[0]==0x1040, f"FAIL {name}: OEP not restored"
    assert struct.unpack_from('<I',new,p+24+64)[0]==0, f"FAIL {name}: checksum kept"
    assert len(new)==len(old), f"FAIL {name}: file size changed"
    for s in ('.text','.rdata'):
        assert secs[s]==before[s], f"FAIL {name}: section {s} moved {before[s]} -> {secs[s]}"
    vs,va,raw,ptr=secs['.rdata']; assert new[ptr:ptr+raw]==old[ptr:ptr+raw], f"FAIL {name}: .rdata bytes changed"
    cert=struct.unpack_from('<II',new,p+24+112+4*8); assert new[cert[0]:cert[0]+11]==b'CERTIFICATE', f"FAIL {name}: certificate offset no longer true"
    vs,va,raw,ptr=secs['.text']
    if exp is not None: assert new[ptr:ptr+raw]==exp, f"FAIL {name}: code mismatch"
    else: assert new[ptr:ptr+raw]==old[ptr:ptr+raw], f"FAIL {name}: plain code changed"
print("ok   .bind dropped, OEP restored, code decrypted in place, no section or overlay moved")
PY

check 'plain.exe not stripped' "$(run "$work/plain.exe")" '"stripped":false'
same plain.exe
check 'not.exe is not a program' "$(run "$work/not.exe")" '"stripped":false'
echo "tool unbind: all passed"
