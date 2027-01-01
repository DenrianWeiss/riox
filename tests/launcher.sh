#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
bin=../srvx/build
out=${RIOX_BUILD_DIR:-build}
tmp=$(mktemp -d /tmp/riox.XXXXXXXX)
pids=""
cleanup() {
  result=$?
  if [ "$result" -ne 0 ]; then cat "$tmp"/*.log >&2; fi
  for p in $pids; do kill "$p" 2>/dev/null || :; wait "$p" || :; done
  rm -rf "$tmp"
}
trap cleanup EXIT
trap 'exit 1' HUP INT TERM
export XDG_CONFIG_HOME="$tmp/conf" XDG_CONFIG_DIRS="$tmp/etc"
ctl(){ node="$1"; shift; "$bin/srvxctl" --endpoint "$tmp/$node.sock" "$@"; }
for name in A B; do
  "$bin/srvxd" --allow-multiple --listen 127.0.0.1:0 --no-discovery --name "$name" --data-dir "$tmp/$name" --endpoint "$tmp/$name.sock" >"$tmp/$name.log" 2>&1 &
  pids="$! $pids"
  tries=0
  until ctl "$name" devices >/dev/null 2>&1; do
    tries=$((tries+1)); [ "$tries" -lt 40 ] || exit 1; sleep .1
  done
done
A=$(ctl A init | cut -f2)
ctl B join "$(ctl A invite)"
B=$(ctl B devices | awk '$4=="self"{print $1}')
export SRVX_ENDPOINT="$tmp/A.sock"
"$out"/rioxd devices | grep -F "$B"
SRVX_ENDPOINT="$tmp/B.sock" "$out"/riox_mock "$A" >"$tmp/mock.log" 2>&1 &
pids="$! $pids"
tries=0
until grep -q ready "$tmp/mock.log"; do
  tries=$((tries+1)); [ "$tries" -lt 40 ] || exit 1; sleep .1
done
test "$("$out"/rioxd list "$B")" = "$(printf 'editor\t编辑器')"
if "$out"/rioxd launch "$B" private 2>/dev/null; then exit 1; fi
"$out"/rioxd launch "$B" editor
grep -x "opened editor" "$tmp/mock.log"
test "$(wc -l < "$tmp/mock.log")" -eq 2
echo "Launcher smoke test passed"

SRVX_ENDPOINT="$tmp/B.sock" "$out"/preview_test source "$A" >"$tmp/preview.log" 2>&1 &
source_pid=$!
pids="$source_pid $pids"
"$out"/preview_test viewer "$B"
"$out"/preview_test reconnect "$B" >"$tmp/reconnect.log" 2>&1 &
viewer=$!
pids="$viewer $pids"
wait_for(){
  tries=0
  until grep -qx "$1" "$tmp/reconnect.log"; do
    tries=$((tries+1)); [ "$tries" -lt 60 ] || exit 1; sleep .1
  done
}
wait_for ready
kill "$source_pid"
wait "$source_pid" || :
wait_for offline
SRVX_ENDPOINT="$tmp/B.sock" "$out"/preview_test source "$A" >"$tmp/preview2.log" 2>&1 &
pids="$! $pids"
wait "$viewer"
grep -x "Reconnected and restored separated window" "$tmp/reconnect.log"
