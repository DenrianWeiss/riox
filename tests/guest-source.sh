#!/bin/bash
set -eu
work=$(mktemp -d)
export HOME=$work XDG_CONFIG_HOME=$work/c XDG_CONFIG_DIRS=$work/etc XDG_RUNTIME_DIR=$work
export SRVX_ENDPOINT=$work/node.sock
pids=""
umask 077
rm -f session-stop vm-allowed vm-invitation vm-endpoint
trap 'kill $pids 2>/dev/null || :; wait || :; rm -rf "$work"; rm -f session-stop vm-allowed vm-invitation vm-endpoint' EXIT
openbox >/dev/null 2>&1 &
pids="$!"
riox/build/vm/srvxd --no-discovery --allow-multiple --listen 10.211.55.4:0 --data-dir "$work/node" --endpoint "$SRVX_ENDPOINT" &
pids="$! $pids"
sleep .8
build/riox_target &
pids="$! $pids"
build/srvx/srvxctl init >/dev/null
echo "$SRVX_ENDPOINT" >vm-endpoint
build/srvx/srvxctl invite >vm-invitation
for n in {1..120};do
 if test -s vm-allowed;then break;fi
 if test -f session-stop;then exit 0;fi
 sleep .25
done
build/rioxd share --trust "$(cat vm-allowed)" --publish riox_target --codec h264 &
pids="$! $pids"
for n in {1..200};do
 if test -f session-stop;then exit 0;fi
 sleep .25
done
