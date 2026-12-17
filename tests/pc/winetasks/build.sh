#!/bin/sh
# build.sh <dll base name> <wine spec> <out dir> [extra flags]: tasks-<dll>-{x64,x86}.exe
set -eu
dll=$1 spec=$2 out=$3; shift 3
here=$(cd "$(dirname "$0")" && pwd); mkdir -p "$out"
for a in x86_64:win64:i386:x64:x64 i686:win32:i386:x86:x86; do
    IFS=: read -r t w _ m n <<X
$a
X
    python3 - "$spec" "$out/$dll-$n.def" "$dll" "$n" <<'P'
import re,sys
spec,out,dll,n=sys.argv[1:]
want={'x64':('win64','x86_64','any'),'x86':('win32','i386','any')}[n]
L=['LIBRARY %s.dll'%dll,'EXPORTS']
for l in open(spec):
    m=re.match(r'@ (stub|cdecl|thiscall|stdcall|varargs|extern)\s+(?:-(?!arch)\S+\s+)*(?:-arch=(\S+)\s+)?([?_A-Za-z]\S*?)(?:\(|\s|$)',l)
    if not m or (m[2] and not set(m[2].split(','))&set(want)): continue
    if m[3].startswith('?') or m[3] in ('_CxxThrowException','__CxxFrameHandler3','_vsnprintf','_purecall','memset','memcpy','__CxxFrameHandler'): L.append('  '+m[3]+('@8' if n=='x86' and m[3]=='_CxxThrowException' else '')+(' DATA' if m[1]=='extern' else ''))
open(out,'w').write('\n'.join(sorted(set(L[2:]),key=str)) and '\n'.join(L[:2]+sorted(set(L[2:])))+'\n')
P
    llvm-dlltool -m $([ $n = x64 ] && echo i386:x86-64 || echo i386) -d "$out/$dll-$n.def" -l "$out/$dll-$n.lib" $([ $n = x86 ] && echo -k)
    printf 'LIBRARY kernel32.dll\nEXPORTS\n%s\n' "$([ $n = x64 ] && printf ' GetCommandLineA\n CreateThread\n WaitForSingleObject\n CreateEventA\n SetEvent\n ResetEvent\n CloseHandle\n Sleep\n GetCurrentThreadId\n GetTickCount\n ExitProcess\n GetStdHandle\n WriteFile' || printf ' GetCommandLineA@0\n CreateThread@24\n WaitForSingleObject@8\n CreateEventA@16\n SetEvent@4\n ResetEvent@4\n CloseHandle@4\n Sleep@4\n GetCurrentThreadId@0\n GetTickCount@0\n ExitProcess@4\n GetStdHandle@4\n WriteFile@20')" > "$out/k32-$n.def"
    llvm-dlltool -m $([ $n = x64 ] && echo i386:x86-64 || echo i386) -d "$out/k32-$n.def" -l "$out/k32-$n.lib" $([ $n = x86 ] && echo -k)
    clang++-18 --target=$t-pc-windows-msvc -O1 -fexceptions -fcxx-exceptions -fms-extensions -fms-compatibility -fms-compatibility-version=17 -fno-sized-deallocation -fno-threadsafe-statics -mstack-probe-size=1000000 -Wno-everything -DSTRESS=3000 "$@" -c "$here/tasks.cpp" -o "$out/tasks-$dll-$n.obj"
    clang++-18 --target=$t-pc-windows-msvc -O1 -fno-exceptions -c -x c++ - -o "$out/rt-$n.obj" <<'C'
extern "C" int _fltused=0;
asm(".section .rdata,\"dr\"\n .balign 8\n .globl \"??_7type_info@@6B@\"\n\"??_7type_info@@6B@\":\n .long 0,0,0,0\n");
C
    lld-link-18 /nologo /machine:$m /subsystem:console /entry:mainCRTStartup /nodefaultlib /safeseh:no /out:"$out/tasks-$dll-$n.exe" "$out/tasks-$dll-$n.obj" "$out/rt-$n.obj" "$out/$dll-$n.lib" "$out/k32-$n.lib"
done
ls -la "$out"/*.exe
