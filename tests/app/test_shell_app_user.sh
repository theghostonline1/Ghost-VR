#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# A game Playden installed with a publisher's sign-in runs as Playden's user (pc/vrtitle/patches/0026). The header is
# taken from the patch and run on this computer with a recorded chown: which games it is for, that the prefix alone
# changes hands, and that a refused change of user is said. The change itself needs root: a console run.
set -euo pipefail
repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
git -C "$work" init -q
git -C "$work" apply --include=native/pw_app_user.h "$repo/pc/vrtitle/patches/0026-app-user.patch"
cat > "$work/t.c" <<'C'
#include "native/pw_app_user.h"
#include <assert.h>
#include <stdlib.h>
static int calls, fail, outside; static unsigned last;
static int rec(const char *p, unsigned u, unsigned g) {
    assert(g == (unsigned)-1); calls++; last = u; if (strncmp(p, "prefix", 6)) outside++;
    if (fail) { errno = EPERM; return -1; } return 0; }
static void put(const char *n, mode_t m) { FILE *f = fopen(n, "w"); assert(f); fputs("x", f); fclose(f); assert(!chmod(n, m)); }
int main(void) {
    const unsigned me = getuid(), other = me + 1; PwAppUser u;
    assert(me != 0);
    assert(!mkdir("game", 0777)); put("game/pdea.token", 0600);
    assert(!pw_app_user_find("game", 0).wanted);                     /* no mark: not one of Playden's */
    assert(!symlink("pdea.token", "game/" PW_APP_USER_MARK));
    assert(!pw_app_user_find("game", 0).wanted);                     /* a link is no mark */
    assert(!unlink("game/" PW_APP_USER_MARK)); put("game/" PW_APP_USER_MARK, 0644);
    u = pw_app_user_find("game", 0); assert(u.wanted && u.uid == me);
    assert(!pw_app_user_find("game", me).wanted);                    /* a title that isn't root stays as it is */
    assert(!mkdir("prefix", 0777) && !mkdir("prefix/.wineserver", 0700) && !mkdir("prefix/.wineserver/s", 0700));
    put("prefix/.wineserver/s/lock", 0600); put("prefix/system.reg", 0666); assert(!symlink("../game/pdea.token", "prefix/link"));
    pw_app_user_give("prefix", me, other, rec, &u);                  /* 3 folders and 2 files, the link and the game alone */
    assert(u.moved == 5 && calls == 5 && !outside && last == other && !u.error);
    calls = 0; u = (PwAppUser){ 0, 0, 0, 0 };
    pw_app_user_give("prefix", me, me, rec, &u); assert(!u.moved && !u.error);   /* already that user's */
    fail = 1; pw_app_user_give("prefix", me, other, rec, &u); assert(!u.moved && u.error == EPERM); fail = 0;
    u = (PwAppUser){ 0, 0, 0, 0 }; pw_app_user_give("none", me, other, rec, &u); assert(u.error == ENOENT);
    assert(pw_app_user_become(other) != 0 && getuid() == me && geteuid() == me);  /* refused without root, and said */
    assert(pw_app_user_become(me) == 0 && pw_app_user_back() != 0);
    puts("ok"); return 0; }
C
(cd "$work" && ${CC:-cc} -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -Wall -Wextra -Werror -I"$work" t.c -o t && ./t > /dev/null)

# The tiles share one logs folder: a session's log is written over one the other user left (console, 12-29: none was).
base=$repo/pc/prospero-win
if [[ -e $base ]]; then
    rev=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["prospero_win"]["revision"])' "$repo/pc/upstream.json")
    tree=$work/pw
    git -C "$base" worktree add --quiet --detach "$tree" "$rev"
    trap 'git -C "$base" worktree remove --force "$tree"; rm -rf "$work"' EXIT
    grep -E '^ *(\[\[ .* \]\] \|\| )?git -C "\$root" apply "\$here/patches/[0-9]{4}-' "$repo/pc/vrtitle/build_title.sh" > "$work/apply.sh"
    (root=$tree here=$repo/pc/vrtitle; set -e; source "$work/apply.sh")
    cat > "$work/log.c" <<'C'
#include "pw_diagnostics.h"
#include <sys/types.h>
uid_t other_user(void) { return 12345; }
int main(int argc, char **argv) {
    if (argc < 2 || pw_diagnostics_open(argv[1], "test", "game", 0) != 0) return 1;
    pw_diagnostics_log("hello"); pw_diagnostics_close("test"); return 0; }
C
    # a build without the VR title's switch keeps prospero-win's own rule and writes none
    for vr in -DPW_VR_TITLE=1 -UPW_VR_TITLE; do
        rm -rf "$work/root"; mkdir -p "$work/root/logs"
        echo old > "$work/root/logs/session-0.log"; echo 0 > "$work/root/logs/next.txt"; chmod 666 "$work"/root/logs/*
        ${CC:-cc} -std=gnu11 -w -D_DARWIN_C_SOURCE $vr -Dgeteuid=other_user -I"$tree/native" -I"$tree/include" -I"$tree/src" \
            "$work/log.c" "$tree/native/pw_diagnostics.c" "$tree/native/ps5log/ps5log.c" -o "$work/log"
        if [[ $vr == -D* ]]; then
            "$work/log" "$work/root"
            grep -q hello "$work/root/logs/session-0.log"
            ! grep -q old "$work/root/logs/session-0.log" || exit 1
        else
            ! "$work/log" "$work/root" || exit 1
        fi
    done
fi
echo ok
