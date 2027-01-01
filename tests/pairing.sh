#!/bin/bash
set -eu
d=$(mktemp -d /tmp/riox-pair.XXXXXXXX)
pids=()
cleanup(){
  for pid in "${pids[@]}";do kill "$pid" 2>/dev/null || true;wait "$pid" || true;done
  rm -rf "$d"
}
trap cleanup EXIT
export HOME=$d XDG_CONFIG_HOME=$d/config XDG_CONFIG_DIRS=$d/etc
start_peers(){
for peer in a b;do
  "$2" --allow-multiple --name "$peer" --no-discovery --listen 127.0.0.1:0 --data-dir "$d/$peer" --endpoint "$d/$peer.sock" >/dev/null &
  pids+=($!)
  for i in {1..50};do [ ! -S "$d/$peer.sock" ] || break;sleep .1;done
done
}
start_peers "$@"
"$1" "$d/a.sock" "$d/b.sock" "${3:-$d/accept.rioxinvite}"
for pid in "${pids[@]}";do kill "$pid";wait "$pid" || true;done
pids=()
start_peers "$@"
"$1" "$d/a.sock" "$d/b.sock"
