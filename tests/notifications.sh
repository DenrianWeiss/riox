#!/bin/bash
set -euo pipefail
base=$(mktemp -d /tmp/riox-notices.XXXXXXXX)
export RIOX_NOTICE_TEST_HOME="$base/history" HOME="$base" XDG_CONFIG_HOME="$base/config" XDG_CONFIG_DIRS="$base/etc"
pids=()
cleanup(){
 for pid in "${pids[@]}";do kill "$pid" 2>/dev/null || true;wait "$pid" || true;done
 rm -rf "$base"
}
trap cleanup EXIT
"$1"
for p in a b;do
 "$3" --allow-multiple --no-discovery --name "$p" --listen 127.0.0.1:0 --data-dir "$base/$p" --endpoint "$base/$p.sock" >/dev/null &
 pids+=($!)
 for i in {1..50};do [ ! -S "$base/$p.sock" ] || break;sleep .1;done
done
"$2" "$base/a.sock" "$base/b.sock" "$base/test.rioxinvite"
SRVX_ENDPOINT="$base/a.sock" "$1" a & a=$!
SRVX_ENDPOINT="$base/b.sock" "$1" b & b=$!
wait "$a"
wait "$b"
echo 'Two-device notification, dismissal and removal passed'
