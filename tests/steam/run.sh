#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# Playden's own Steam tests on the ported code (engine/playden), built for the Mac on Homebrew's curl,
# OpenSSL and zstd with the same OpenSSL shim the console build uses.
set -euo pipefail
cd "$(dirname "$0")/../.."
root=engine/playden
out=${TMPDIR:-/tmp}/ghostvr-steam
mkdir -p "$out/obj"
brew=${HOMEBREW_PREFIX:-/opt/homebrew}
flags=(-std=c++17 -O1 -g -w -DPLAYDEN_DEPOT_HOST=1 -I$root/src -Iengine/playden_compat -I$root/third_party/lzma-sdk
       -I$root/third_party/zstd -I$root/third_party/stb -I$root/third_party/qrcodegen -I$root/third_party/miniz
       -I$brew/opt/curl/include -I$brew/opt/openssl@3/include)
libs=(-L$brew/opt/curl/lib -L$brew/opt/openssl@3/lib -L$brew/opt/zstd/lib -lcurl -lcrypto -lzstd)
sources=($(grep -E '^src/.*\.cpp$' $root/FILES | sed "s#^#$root/#") engine/playden_compat/password_crypto.cpp)
objects=()
for source in "${sources[@]}"; do
  object=$out/obj/$(echo "$source" | tr / _).o
  objects+=("$object")
  if [[ ! -f $object || $source -nt $object ]]; then
    clang++ "${flags[@]}" -c "$source" -o "$object" &
    while (( $(jobs -rp | wc -l) >= 6 )); do sleep 0.2; done
  fi
done
wait
cc -std=c11 -O1 -w -I$root/third_party/lzma-sdk -c $root/third_party/lzma-sdk/LzmaDec.c -o "$out/obj/lzma.o"
cc -std=c11 -O1 -w -c $root/third_party/miniz/miniz.c -o "$out/obj/miniz.o"
rm -f "$out/libsteam.a"
ar rcs "$out/libsteam.a" "${objects[@]}" "$out/obj/lzma.o" "$out/obj/miniz.o"
fail=0
run() {
  local name=$1; shift
  clang++ "${flags[@]/-std=c++17/-std=c++20}" $root/tests/$name.cpp "$out/libsteam.a" "${libs[@]}" -o "$out/$name"
  if "$out/$name" "$@"; then echo "ok $name"; else echo "FAILED $name"; fail=1; fi
}
run auth_messages_test $root/fixtures/steam/auth
run steam_depot_chunk_test
run steam_depot_manifest_test $root/fixtures/steam/manifest
run cdn_client_test
run depot_installer_test $root/fixtures/steam/appinfo
# G3 (research/13): the Steam host's handoff, Valve's client install and the host's own core.
run runtime_online_session_test
run runtime_steam_client_install_test
cc -std=c11 -O1 -Wall -Wextra -Werror -c engine/steam-host/core/shc.c -o "$out/obj/shc.o"
clang++ -std=c++20 -O1 -g $root/tests/steam_host_core_test.cpp "$out/obj/shc.o" -o "$out/steam_host_core_test"
if "$out/steam_host_core_test"; then echo "ok steam_host_core_test"; else echo "FAILED steam_host_core_test"; fail=1; fi
# The bridge's G3 half (no network): client unpack, handoff into a bottle, read back by the host's parser.
sh engine/steam-host/build.sh "$out/steam-host" > /dev/null
cc -std=c11 -O1 -w -I$root/third_party/qrcodegen -c $root/third_party/qrcodegen/qrcodegen.c -o "$out/obj/qr.o"
clang++ "${flags[@]}" -Iengine engine/gv_steam.cpp tests/steam/gv_steam_online_test.cpp "$out/obj/qr.o" "$out/obj/shc.o" \
  "$out/libsteam.a" "${libs[@]}" -o "$out/gv_steam_online_test"
if "$out/gv_steam_online_test" "$out/steam-host/steam.exe"; then echo "ok gv_steam_online_test"; else echo "FAILED gv_steam_online_test"; fail=1; fi
# Ghost VR's steam.exe itself under Wine against a stand-in client (engine/steam-host/test, about a minute; skips
# without Wine): handoff read/kept/deleted, client hash, token and SteamID to the client, ownership, ready file.
if engine/steam-host/test/run_host_sim.sh | tail -1 | tee /dev/stderr | grep -q -e 'all passed' -e '^skip'; then
  echo "ok steam_host_sim"
else
  echo "FAILED steam_host_sim"; fail=1
fi
# The bridge's Steam half against the real Steam, as far as it goes signed out (needs a network).
if [[ ${GV_STEAM_LIVE:-} == 1 ]]; then
  cc -std=c11 -O1 -w -I$root/third_party/qrcodegen -c $root/third_party/qrcodegen/qrcodegen.c -o "$out/obj/qr.o"
  clang++ "${flags[@]}" -Iengine engine/gv_steam.cpp tests/steam/gv_steam_cli.cpp "$out/obj/qr.o" "$out/libsteam.a" "${libs[@]}" -o "$out/gv_steam_cli"
  live=$(mktemp -d "$out/live.XXXXXX")
  "$out/gv_steam_cli" "$live" /etc/ssl/cert.pem || fail=1
  rm -rf "$live"
fi
exit $fail
