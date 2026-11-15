#!/bin/sh
# The patched WiVRn tree every build uses (Mac server, Mac stand-in client, PS5
# server, client APK): refs/WiVRn at the pinned tag plus remote/patches/wivrn/*.patch
# in order, at remote/build/wivrn-src. refs/WiVRn itself is never edited.
# Re-made when the tag or a patch changes; files that come out the same keep
# their timestamps, so builds only redo what a patch touched. Prints the path.
#   remote/tools/wivrn_src.sh
#   GV_WIVRN_PATCHES=client remote/tools/wivrn_src.sh
# client: the PS5 WiVRn client's tree (Stream from PC). It talks to the stock
# WiVRn server, so it gets only the patches named in patches/wivrn/client.series
# (none that change the protocol hash) plus patches/wivrn-client/*.patch, at
# remote/build/wivrn-src-client. check_protocol.sh client checks its hash.
set -eu
TAG=${GV_WIVRN_TAG:-v26.9}
HERE=$(cd "$(dirname "$0")" && pwd)
GV=$(cd "$HERE/../.." && pwd)
REFS=${GHOSTVR_REFS:-$GV/../ghostvr/refs}
P=$GV/remote/patches/wivrn
SET=${GV_WIVRN_PATCHES:-server}
case $SET in
server)
	OUT=$GV/remote/build/wivrn-src
	PATCHES=$(ls "$P"/*.patch 2>/dev/null || true)
	;;
client)
	OUT=$GV/remote/build/wivrn-src-client
	PATCHES=$(sed -e 's/#.*//' -e '/^[[:space:]]*$/d' "$P/client.series" | while read -r n; do
		[ -f "$P/$n" ] || { echo "wivrn_src: client.series names $n, not in $P" >&2; exit 1; }
		echo "$P/$n"
	done; ls "$GV"/remote/patches/wivrn-client/*.patch 2>/dev/null || true)
	;;
*) echo "wivrn_src: GV_WIVRN_PATCHES=$SET (server or client)" >&2; exit 2 ;;
esac
stamp=$( (echo "$TAG $SET"; for p in $PATCHES; do cat "$p"; done) | shasum | cut -c1-16)
if [ -f "$OUT/.gv-stamp" ] && [ "$(cat "$OUT/.gv-stamp")" = "$stamp" ]; then
	echo "$OUT"
	exit 0
fi
T=$OUT.tmp
rm -rf "$T" && mkdir -p "$T"
git -C "$REFS/WiVRn" archive "$TAG" | tar -x -C "$T"
for p in $PATCHES; do
	# The tree sits inside our own git worktree: without the ceiling, git apply
	# takes it for a subdirectory of that repo and quietly skips every path.
	(cd "$T" && GIT_CEILING_DIRECTORIES=$(dirname "$T") git apply --whitespace=nowarn "$p") || { echo "wivrn_src: $(basename "$p") does not apply to $TAG" >&2; exit 1; }
	echo "wivrn_src: applied $(basename "$p")" >&2
done
for p in $PATCHES; do # each patch must have changed something
	f=$(sed -n 's#^+++ b/##p' "$p" | head -1)
	cmp -s "$T/$f" "$REFS/WiVRn/$f" 2>/dev/null && { echo "wivrn_src: $(basename "$p") left $f unchanged" >&2; exit 1; }
done
echo "$stamp" >"$T/.gv-stamp"
mkdir -p "$OUT"
# Files that changed get the time now (git archive dates everything to the
# commit), so a build never keeps objects made from the previous content.
rsync -a --checksum --delete --out-format='%n' "$T/" "$OUT/" | while read -r f; do
	if [ -f "$OUT/$f" ]; then touch "$OUT/$f"; fi
done
rm -rf "$T"
echo "$OUT"
