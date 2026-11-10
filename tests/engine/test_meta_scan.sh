#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# gv-tool `meta` reads Meta's oculus:// callback back from the browser's memory in every form it can be
# written there: a redirect's plain address, a JSON reply's escapes, an HTML link's &amp;, percent-encoded
# inside another address, oculus-client://, UTF-16. Runs the Mac build on files (file=<path>).
set -euo pipefail
cd "$(dirname "$0")/../.."
tool=engine/out/gv-tool
[[ -x $tool ]] || bash engine/build_tool.sh mac >/dev/null
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
T=0123456789abcdef
B='AbCd-_xY12%2Bz'
want="oculus://native-sso-callback?token=$T&blob=$B"
pass=0; failn=0
run() {  # name, file, expected ("fail:<text>" or the url)
  local out
  out=$(printf 'GVT1\nmeta\ntoken=%s\nfile=%s\n\n' "$T" "$2" | "$tool" 2>&1 | tail -1) || true
  if [[ $3 == fail:* ]]; then
    if [[ $out == fail* && $out == *"${3#fail:}"* ]]; then pass=$((pass+1)); else echo "FAIL $1: $out"; failn=$((failn+1)); fi
  else
    if [[ $out == "ok {\"url\":\"$3\"}" ]]; then pass=$((pass+1)); else echo "FAIL $1: $out"; failn=$((failn+1)); fi
  fi
}
printf 'junk HTTP/1.1 302\r\nLocation: %s\r\n\r\n' "$want" > "$work/plain"; run plain "$work/plain" "$want"
printf 'for (;;);{"payload":{"redirect_uri":"oculus:\\/\\/native-sso-callback?token=%s\\u0026blob=%s"}}' "$T" "$B" > "$work/json"
run json "$work/json" "$want"
printf '<a href="oculus://native-sso-callback?token=%s&amp;blob=%s">Continue</a>' "$T" "$B" > "$work/html"; run html "$work/html" "$want"
printf 'https://x/?next=oculus%%3A%%2F%%2Fnative-sso-callback%%3Ftoken%%3D%s%%26blob%%3D%s&other=1' "$T" "AbCd-_xY12%252Bz" > "$work/pct"
run percent "$work/pct" "$want"
printf 'Location: oculus-client://native-sso-callback?token=%s&blob=%s\r\n' "$T" "$B" > "$work/client"
run client "$work/client" "oculus-client://native-sso-callback?token=$T&blob=$B"
python3 -c "import sys;open(sys.argv[1],'wb').write(b'\x00\x01'+sys.argv[2].encode('utf-16-le')+b'\x00\x00')" "$work/wide" "$want"
run utf16 "$work/wide" "$want"
printf 'Location: oculus://native-sso-callback?token=ffffffffffffffff&blob=old\r\n' > "$work/other"
run other "$work/other" "fail:another sign-in's 1"
printf 'Location: oculus://native-sso-callback?token=ffffffffffffffff&blob=old\r\n...\r\nLocation: %s\r\n' "$want" > "$work/both"
run older-then-ours "$work/both" "$want"
printf 'Location: oculus://native-sso-callback?token=%s\r\n' "$T" > "$work/noblob"; run no-blob "$work/noblob" "fail:without a blob 1"
printf 'OCULUS://native-sso-callback?token=%s&blob=%s"' "$T" "$B" > "$work/upper"
run upper "$work/upper" "OCULUS://native-sso-callback?token=$T&blob=$B"
echo "test_meta_scan: $pass passed, $failn failed"
[[ $failn == 0 ]]
