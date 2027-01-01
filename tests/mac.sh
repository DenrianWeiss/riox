#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
bin=../srvx/build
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
build/riox_target.app/Contents/MacOS/riox_target >"$tmp/target.log" 2>&1 &
pids="$! $pids"
sleep 2
build/rioxd windows --publish org.cirnobox.riox-test |grep RioxTest
SRVX_ENDPOINT="$tmp/B.sock" build/rioxd share --trust "$A" --publish org.cirnobox.riox-test --codec h264 >"$tmp/share.log" 2>&1 &
pids="$! $pids"
sleep 1
build/media_probe "$B"
