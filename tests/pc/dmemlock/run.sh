#!/usr/bin/env bash
# The lock of Wine's direct memory (pc/vrtitle/patch_ntdll_dmemlock.py): each kit's own ntdll.prx has to hang on a
# simulated console scheduler as shipped, and get every thread through once patched. The C version, pc/wine-kit/dmem-lock.patch,
# has to make the same change to prospero-win's source.
#   run.sh [ntdll.prx ...]     (the kits in pc/dl and the runtime fix's by default)
set -u
cd "$(dirname "$0")/../../.."
tool=pc/refs/boilerplate-3059751/build/host/ps5-native-tool src=pc/prospero-win-src
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT; fail=0
files=("$@")
if [ ${#files[@]} = 0 ]; then
    for kit in 0.12 0.28 0.48; do files+=("$(cd pc/dl 2>/dev/null && pwd)/playden-kit-$kit-runtime/lib/wine/x86_64-unix/ntdll.prx"); done
fi
if [ ! -x "$tool" ] || [ ! -f "${files[0]}" ] || ! arch -x86_64 /usr/bin/true 2>/dev/null; then echo "dmemlock: skipped (needs the kits, their tool and Rosetta)"; exit 0; fi
clang -target x86_64-apple-macos12 -std=gnu11 -O1 -mavx2 -Wall -Wextra -Werror -I"$src" tests/pc/dmemlock/lock.c -o "$out/lock" || exit 2
cat >"$out/where.py" <<'P'
# "name slot" of every import, then the four functions: the lock is taken in the source's order of functions
import struct, sys
sys.path.insert(0, 'pc/vrtitle')
import patch_ntdll_dmemlock as p
d = open(sys.argv[1], 'rb').read()
pho = struct.unpack_from('<Q', d, 32)[0]; pe, pn = struct.unpack_from('<HH', d, 0x36)
segs = [(pho + i * pe,) + struct.unpack_from('<IIQQQQQQ', d, pho + i * pe) for i in range(pn)]
loads = [s for s in segs if s[1] == 1]
off = lambda va: next(s[3] + va - s[4] for s in loads if s[4] <= va < s[4] + s[6])
dyn = next(s for s in segs if s[1] == 2); t = {}
for i in range(0, dyn[6], 16):
    a, b = struct.unpack_from('<qQ', d, dyn[3] + i); t.setdefault(a, b)
names = {p.nid(n): n for n in ('usleep', 'memmove', 'memset', 'memcpy')}
with open(sys.argv[2], 'w') as f:
    for table, size in ((7, 8), (0x17, 2)):
        for i in range(0, t.get(size, 0), 24):
            slot, info, _ = struct.unpack_from('<QQq', d, off(t[table]) + i)
            if info & 0xffffffff in (6, 7) and info >> 32:
                text = off(t[5]) + struct.unpack_from('<I', d, off(t[6]) + (info >> 32) * 24)[0]
                f.write('%s %x\n' % (names.get(d[text:text + 11], '-'), slot))
text = next(s for s in loads if s[4] == 0); code = d[text[3]:text[3] + text[6]]
heads = []; at = code.find(p.HEAD)
while at >= 0: heads.append(at); at = code.find(p.HEAD, at + 1)
start = lambda h: next(a for a in range(h & ~15, 0, -16) if code[a - 1] == 0xcc)   # the padding before a function
print(*('%x' % start(heads[i]) for i in (0, 4, len(heads) - 3, len(heads) - 2)))
P
one() {   # one <ntdll.prx> <its number>: writes $out/<n>.txt
    local prx=$1 n=$2 name; name=$(echo "$1" | sed -E 's#.*playden-kit-([0-9.]+)-runtime.*#kit \1#')
    cp "$prx" "$out/$n.prx"
    if grep -q '^' <(python3 pc/vrtitle/patch_ntdll_dmemlock.py "$out/$n.prx" "$tool" 2>&1 | grep "waits sleep"); then
        "$tool" self --extract --file "$prx" --out "$out/$n.old" >/dev/null && "$tool" self --extract --file "$out/$n.prx" --out "$out/$n.new" >/dev/null
        python3 pc/vrtitle/patch_ntdll_dmemlock.py "$out/$n.prx" "$tool" | grep -q "already patched" || echo "FAIL $name: a second run patches again"
        for v in old new; do
            # shellcheck disable=SC2046
            arch -x86_64 "$out/lock" "$out/$n.$v" "$out/$n.imports" $(python3 "$out/where.py" "$out/$n.$v" "$out/$n.imports") >"$out/$n.$v.txt" 2>&1
        done
        grep -q '^HANG' "$out/$n.old.txt" && echo "ok   $name as shipped: $(cat "$out/$n.old.txt")" || echo "FAIL $name as shipped should hang: $(cat "$out/$n.old.txt")"
        grep -q '^all through' "$out/$n.new.txt" && echo "ok   $name patched: $(cat "$out/$n.new.txt")" || echo "FAIL $name patched: $(cat "$out/$n.new.txt")"
    else echo "FAIL $name: not patched"; fi
}
n=0; for f in "${files[@]}"; do n=$((n + 1)); one "$f" $n >"$out/$n.txt" & done; wait
for i in $(seq $n); do cat "$out/$i.txt"; done
grep -q FAIL "$out"/*.txt && fail=1
[ $fail = 0 ] && echo "dmemlock: all passed" || echo "dmemlock: FAILED"
exit $fail
