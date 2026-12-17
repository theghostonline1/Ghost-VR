#!/usr/bin/env bash
# The task runtime of patch 1902 against Microsoft's own msvcr110.dll and msvcr120.dll, on the x86-64 box:
# tasks.cpp calls it the way Visual C++'s headers do, once on Microsoft's DLL (a reference prefix with the
# redistributables, never in this repo) and once on ours, and every line must be equal. One line may differ:
# "scheduled owner" is a race in the test itself (the chore can be done before the main thread looks).
#
#   tests/pc/winetasks/run_box.sh        BOX=box
#
# On the box: ~/gvr/sf/build (a host build of the pinned Wine with the patch), ~/gvr/sf/native/pfx (the
# reference prefix) and the specs in ~/gvr/wine/base.
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
box=${BOX:-box}
ssh "$box" 'mkdir -p gvr/sf/winetasks'
scp -q "$here/tasks.cpp" "$here/build.sh" "$box:gvr/sf/winetasks/"
ssh "$box" bash -s <<'BOX'
cd ~/gvr/sf; export WINEDEBUG=-all DISPLAY=; fail=0
for t in msvcr110 msvcr120; do
    defs=; [ $t = msvcr110 ] && defs=-DTOKENS
    sh winetasks/build.sh $t ~/gvr/wine/base/dlls/$t/$t.spec winetasks/$t $defs > winetasks/$t.log 2>&1 || { tail winetasks/$t.log; exit 1; }
    for n in x64 x86; do
        WINEPREFIX=$PWD/native/pfx WINEDLLOVERRIDES="$t=n" timeout 60 wine winetasks/$t/tasks-$t-$n.exe 2> /dev/null | grep -v '^scheduled owner' > winetasks/$t-$n.want
        for i in 1 2 3 4 5; do
            WINEPREFIX=$PWD/ours/pfx timeout 60 build/wine winetasks/$t/tasks-$t-$n.exe 2> /dev/null | grep -v '^scheduled owner' > winetasks/$t-$n.got
            if [ "$(wc -l < winetasks/$t-$n.want)" -gt 50 ] && cmp -s winetasks/$t-$n.want winetasks/$t-$n.got; then echo "ok   $t $n"; else echo "FAIL $t $n"; diff winetasks/$t-$n.want winetasks/$t-$n.got | head; fail=1; fi
        done | sort | uniq -c
    done
done
exit $fail
BOX
