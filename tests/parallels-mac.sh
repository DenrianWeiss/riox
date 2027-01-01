#!/bin/bash
# Run from riox with the private, prebuilt Ubuntu test tree as the first argument.
set -eu
dir=$1
[[ "$dir" =~ ^/var/tmp/riox\.[a-zA-Z0-9]+$ ]] || exit 1
guest(){ prlctl exec 'Ubuntu Linux' "runuser -u catball -- bash -c 'cd $dir && $1'"; }
tmp=$(mktemp -d /tmp/riox-vm-XXXXXXXX)
pids=""
finish(){
  for pid in $pids;do kill "$pid" 2>/dev/null || :; done
  guest "touch session-stop" >/dev/null || :
  wait || :
  if [ -f "$tmp/guest" ];then tail -12 "$tmp/guest";fi
  rm -rf "$tmp"
}
trap finish EXIT
guest "xvfb-run -a bash riox/tests/guest-source.sh" >"$tmp/guest" 2>&1 &
job=$!
export SRVX_ENDPOINT="$tmp/test.sock" XDG_CONFIG_HOME="$tmp/conf" XDG_CONFIG_DIRS="$tmp/etc"
../srvx/build/srvxd --no-discovery --allow-multiple --listen 10.211.55.2:0 --data-dir "$tmp/data" --endpoint "$SRVX_ENDPOINT" >"$tmp/log" 2>&1 &
pids="$!"
sleep 4
kill -0 "$job" || exit 1
invite=$(guest 'cat vm-invitation' | tr -d '\r')
../srvx/build/srvxctl join "$invite"
id=$(../srvx/build/srvxctl devices|awk '$4=="self"{print $1}')
peer=$(../srvx/build/srvxctl devices|awk '$4!="self"{print $1;exit}')
[[ "$id" =~ ^[a-f0-9]{64}$ ]] || exit 1
guest "echo $id > vm-allowed"
sleep 2
if [ "${2:-}" = reverse ];then
  build/riox_target.app/Contents/MacOS/riox_target &
  pids="$! $pids"
  build/rioxd share --trust "$peer" --publish org.cirnobox.riox-test --codec h264 &
  pids="$! $pids"
  sleep 2
  guest "SRVX_ENDPOINT=\$(cat vm-endpoint) build/media_probe $id"
else
  build/view_test "$peer"
  build/media_probe "$peer"
fi
