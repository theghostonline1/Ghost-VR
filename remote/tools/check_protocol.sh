#!/bin/sh
# Checks that our build of WiVRn's common/ speaks the same protocol as an
# official WiVRn client release: builds protocol_hash from the pinned source,
# then looks for that 64-bit constant in the release APK's libwivrn.so.
#   remote/tools/check_protocol.sh [tag]      (default v26.9)
#   remote/tools/check_protocol.sh patched [BINARY]
#   remote/tools/check_protocol.sh client [BINARY]
# patched: the hash of our tree (tools/wivrn_src.sh, Path B patches), looked for
# in BINARY (default: the Mac stand-in client; later our APK's libwivrn.so). A
# Path B client and server must both carry it.
# client: the PS5 client's tree (wivrn_src.sh GV_WIVRN_PATCHES=client) must hash
# to the stock tag's value (it talks to the stock server); with BINARY, the
# constant is also looked for in it (the Mac PS5-client stand-in by default).
set -eu
MODE=stock
if [ "${1:-}" = patched ] || [ "${1:-}" = client ]; then
	MODE=$1
	shift
	BIN=${1:-}
	set --
fi
TAG=${1:-v26.9}
HERE=$(cd "$(dirname "$0")" && pwd)
GV=$(cd "$HERE/../.." && pwd)
REFS=${GHOSTVR_REFS:-$GV/../ghostvr/refs}
W=$REFS/WiVRn
D=$REFS/wivrn-deps
O=/opt/homebrew/opt/openssl@3
OUT=${TMPDIR:-/tmp}/ghostvr-wivrn-check
mkdir -p "$OUT"

src_tag=$(git -C "$W" describe --tags --exact-match 2>/dev/null || echo unknown)
[ "$src_tag" = "$TAG" ] || { echo "refs/WiVRn is at $src_tag, not $TAG" >&2; exit 2; }

STOCK_W=$W
[ $MODE = patched ] && W=$("$HERE/wivrn_src.sh")
[ $MODE = client ] && W=$(GV_WIVRN_PATCHES=client "$HERE/wivrn_src.sh")
clang++ -std=c++23 -O1 -w -I"$W/common" -I"$W/external" -I"$D/pfr-boost-1.89.0/include" \
  -I"$D/OpenXR-SDK-release-1.1.58/include" -I"$O/include" "$HERE/protocol_hash.cpp" \
  "$W/common/crypto.cpp" "$W/common/smp.cpp" -L"$O/lib" -lcrypto -o "$OUT/protocol_hash"
hash=$("$OUT/protocol_hash" | awk '/protocol_version/ {print $2}')
echo "source $TAG ${MODE} protocol_version $hash"
if [ $MODE = client ]; then
	clang++ -std=c++23 -O1 -w -I"$STOCK_W/common" -I"$STOCK_W/external" -I"$D/pfr-boost-1.89.0/include" \
	  -I"$D/OpenXR-SDK-release-1.1.58/include" -I"$O/include" "$HERE/protocol_hash.cpp" \
	  "$STOCK_W/common/crypto.cpp" "$STOCK_W/common/smp.cpp" -L"$O/lib" -lcrypto -o "$OUT/protocol_hash_stock"
	stock=$("$OUT/protocol_hash_stock" | awk '/protocol_version/ {print $2}')
	[ "$hash" = "$stock" ] || { echo "client tree hash $hash is not the stock $TAG hash $stock" >&2; exit 1; }
	echo "client tree = stock $TAG protocol"
	[ -n "$BIN" ] || exit 0
	python3 -I "$HERE/find_const_arm64.py" "$BIN" "$hash"
	exit $?
fi
if [ $MODE = patched ]; then
	BIN=${BIN:-$GV/remote/build/mac/wivrn-client/bin/wivrn}
	python3 -I "$HERE/find_const_arm64.py" "$BIN" "$hash"
	exit $?
fi

apk=$OUT/WiVRn-$TAG.apk
[ -s "$apk" ] || curl -sSL -o "$apk" "https://github.com/WiVRn/WiVRn/releases/download/$TAG/WiVRn-release.apk"
rm -rf "$OUT/x" && mkdir -p "$OUT/x"
unzip -o -q "$apk" lib/arm64-v8a/libwivrn.so -d "$OUT/x"
python3 -I "$HERE/find_const_arm64.py" "$OUT/x/lib/arm64-v8a/libwivrn.so" "$hash"
