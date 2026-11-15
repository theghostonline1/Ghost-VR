#!/bin/sh
# The console's Avcap2 open path (ps5/gv_avcap.h) with Sony's calls faked: sizes a smaller TV
# takes, grants, bitrates (tests/avcap_open_test.c). AVC_VERBOSE=1 prints the capture's log.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
GV=$(cd "$HERE/../.." && pwd)
mkdir -p "$GV/remote/build/mac/tests"
cc -Wall -Wextra -Wno-unused-function -Wno-unused-parameter -I "$GV/remote/ps5" \
	-o "$GV/remote/build/mac/tests/avcap_open_test" "$HERE/avcap_open_test.c"
exec "$GV/remote/build/mac/tests/avcap_open_test"
