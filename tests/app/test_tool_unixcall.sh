#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# gv-tool's unixcall (engine/gv_unixcall.h): no call in ntdll.dll's code leads through Wine's Unix call pointer any more,
# so a code scan (UEVR, REFramework) can't walk into the PS5's own modules (RESIDENT EVIL 7 533). A copy of the Mac's
# Wine 11 is patched and still starts and runs programs, whose every Unix call from ntdll.dll goes through the stub.
# ntdll.dll files named in GVR_NTDLLS (the kits' own) are patched and read back too. Needs MinGW-w64 and Wine.
set -uo pipefail
cd "$(dirname "$0")/../.."
wine=${GVR_WINE:-$HOME/.local/opt/wine-11.0_1/Wine Stable.app/Contents/Resources/wine}
[ -x "$wine/bin/wine" ] && command -v x86_64-w64-mingw32-gcc >/dev/null || { echo "tool unixcall: skipped (no Wine or no MinGW-w64)"; exit 0; }
work=$(mktemp -d "${TMPDIR:-/tmp}/gv-unixcall.XXXXXX")
trap 'WINEPREFIX="$work/prefix" "$work/wine/bin/wineserver" -k 2>/dev/null; rm -rf "$work"' EXIT
fail=0
ok() { if [ "$1" = 0 ]; then echo "ok   $2"; else echo "FAIL $2"; fail=1; fi; }
if [ -n "${GV_TOOL:-}" ]; then cp "$GV_TOOL" "$work/gv-tool"; else GV_TOOL_OUT="$work/gv-tool" engine/build_tool.sh mac >/dev/null 2>&1 || { echo "FAIL gv-tool builds"; exit 1; }; fi
run() { printf 'GVT1\nunixcall\npath=%s\n\n' "$1" | "$work/gv-tool"; }
# the calls and jumps through the pointer, the calls and jumps to the stub, and whether the stub is right
sites() {
    python3 -I - "$1" <<'PY'
import struct, sys
d = open(sys.argv[1], 'rb').read()
u32 = lambda at: struct.unpack_from('<I', d, at)[0]
pe = u32(0x3c); opt = pe + 24; o = opt + struct.unpack_from('<H', d, pe + 20)[0]
secs = [struct.unpack_from('<IIII', d, o + 40 * i + 8) for i in range(struct.unpack_from('<H', d, pe + 6)[0])]
off = lambda r: next(raw + r - va for vs, va, rs, raw in secs if va <= r < va + max(vs, rs))
e = off(u32(opt + 112)); names, ords, funcs = u32(e + 32), u32(e + 36), u32(e + 28)
def export(name):
    for i in range(u32(e + 24)):
        at = off(u32(off(names) + 4 * i))
        if d[at:d.index(b'\0', at)] == name:
            return u32(off(funcs) + 4 * struct.unpack_from('<H', d, off(ords) + 2 * i)[0])
pointer = export(b'__wine_unix_call_dispatcher')
size, va, _, raw = secs[0]
t = d[raw:raw + size]; stub = va + size - 10
def count(ops, need, to):
    n = 0
    for op in ops:
        k = t.find(op)
        while k >= 0 and k + need <= len(t):
            n += va + k + need + struct.unpack_from('<i', t, k + need - 4)[0] == to
            k = t.find(op, k + 1)
    return n
through, stubs = count((b'\xff\x15', b'\xff\x25'), 6, pointer), count((b'\xe8', b'\xe9'), 5, stub)
s = t[-10:]
good = s[:3] == b'\x4c\x8b\x1d' and stub + 7 + struct.unpack_from('<i', s, 3)[0] == pointer and s[7:] == b'\x41\xff\xe3'
print(through, stubs if good else 0, 'stub' if good else 'none')
PY
}

cp -Rc "$wine" "$work/wine" 2>/dev/null || cp -R "$wine" "$work/wine"
dll="$work/wine/lib/wine/x86_64-windows/ntdll.dll"
read -r before _ < <(sites "$dll")
[ "$before" -gt 0 ]; ok $? "Wine as it is: $before calls through the pointer"
run "$dll" | grep -q '"patched":true'; ok $? "patched"
[ "$(sites "$dll")" = "0 $before stub" ]; ok $? "none left, the same $before go to the stub"
sum=$(cksum <"$dll"); run "$dll" | grep -q 'already patched' && [ "$(cksum <"$dll")" = "$sum" ]; ok $? "a second time leaves it"
[ "$(wc -c <"$dll")" = "$(wc -c <"$wine/lib/wine/x86_64-windows/ntdll.dll")" ] && [ ! -e "$dll.ghostvr-new" ]; ok $? "the same size, nothing left beside it"
# dbg output, process start, debug strings, system time, module loads: ntdll.dll's own Unix calls
cat >"$work/client.c" <<'C'
#include <windows.h>
#include <stdio.h>
int main(int argc, char **argv) {
    if (argc > 1) return 7;
    for (int i = 0; i < 2000; i++) { LARGE_INTEGER t; QueryPerformanceCounter(&t); FILETIME f; GetSystemTimePreciseAsFileTime(&f); }
    HMODULE m = LoadLibraryA("winmm.dll");                 /* a DLL with a Unix half of its own */
    OutputDebugStringA("through the stub\n");
    char self[MAX_PATH], line[MAX_PATH + 8]; GetModuleFileNameA(NULL, self, MAX_PATH); snprintf(line, sizeof line, "\"%s\" x", self);
    STARTUPINFOA si = {.cb = sizeof si}; PROCESS_INFORMATION pi; DWORD code = 0;
    if (CreateProcessA(NULL, line, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) { WaitForSingleObject(pi.hProcess, 60000); GetExitCodeProcess(pi.hProcess, &code); }
    printf("%d %lu\n", m != NULL, code);
    return 0;
}
C
x86_64-w64-mingw32-gcc -O1 -o "$work/client.exe" "$work/client.c" || fail=1
export WINEPREFIX="$work/prefix" WINEDLLOVERRIDES="mscoree,mshtml="
WINEDEBUG=-all "$work/wine/bin/wineboot" -i >/dev/null 2>&1; ok $? "a new prefix comes up on it"
out=$(WINEDEBUG=+debugstr "$work/wine/bin/wine" "$work/client.exe" 2>"$work/err.txt" | tr -d '\r')
[ "$out" = "1 7" ]; ok $? "a program loads DLLs and starts another ($out)"
grep -q 'through the stub' "$work/err.txt"; ok $? "Wine's own messages still come out"
run "$work/client.exe" | grep -q '"patched":false,"code":3'; ok $? "another file is left alone"
printf 'MZ' >"$work/short.dll"; run "$work/short.dll" | grep -q '"code":2'; ok $? "a cut off file is left alone"
run "$work/wine/lib/wine/i386-windows/ntdll.dll" | grep -q '"patched":false'; ok $? "the 32-bit one is left alone"
n=0
IFS=: read -r -a kits <<<"${GVR_NTDLLS:-}"
for kit in ${kits[@]+"${kits[@]}"}; do
    n=$((n + 1)); cp "$kit" "$work/kit$n.dll"; read -r before _ < <(sites "$kit")
    run "$work/kit$n.dll" | grep -q '"patched":true' && [ "$before" -gt 0 ] && [ "$(sites "$work/kit$n.dll")" = "0 $before stub" ] && run "$work/kit$n.dll" | grep -q 'already patched'
    ok $? "kit file $n: $before calls, all to the stub"
done
[ $fail = 0 ] && echo "tool unixcall: all passed" || echo "tool unixcall: FAILED"
exit $fail
