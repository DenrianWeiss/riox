#!/bin/bash
# Run only under an isolated Xvfb.
set -eu
gate=$1
label=$2
role=$3
umask 077
mkdir "$gate"
work=$(mktemp -d)
export RIOX_TEST_SYNC=1 RIOX_TEST_XVFB=1 TMPDIR=$work HOME=$work XDG_RUNTIME_DIR=$work XDG_CONFIG_HOME=$work/c XDG_CONFIG_DIRS=$work/etc SRVX_ENDPOINT=$work/node.sock QT_QPA_PLATFORM=xcb
unset WAYLAND_DISPLAY DBUS_SESSION_BUS_ADDRESS
pids=""
cleanup(){ kill $pids 2>/dev/null || :;wait || :; rm -rf "$work" "$gate"; }
trap cleanup EXIT
openbox >/dev/null 2>&1 &
pids=$!
"${RIOX_LINUX_SRVXD:-riox/build/vm/srvxd}" --no-discovery --allow-multiple --listen 10.211.55.4:0 --data-dir "$work/node" --endpoint "$SRVX_ENDPOINT" &
pids="$! $pids"
sleep 1
build/srvx/srvxctl init >/dev/null
build/srvx/srvxctl invite >"$gate/invite"
if [[ "$role" = host && -z ${RIOX_STREAM_BENCH:-} ]];then
 export LD_LIBRARY_PATH=$PWD/real-app/files/usr/lib/aarch64-linux-gnu:$LD_LIBRARY_PATH
 real-app/files/usr/bin/xterm -fa Monospace -fs 15 -geometry 80x23 -title "$label" -bg '#183052' -fg white -e python3 -c '
import os,tty,sys
tty.setraw(0)
print("Riox terminal on Ubuntu\r\nPress K to confirm input",flush=True)
while True:
 if os.read(0,1).lower()==b"k":
  print("\033]0;"+sys.argv[1]+" accepted\007\r\n\033[42mInput K received\033[0m",flush=True)
' "$label" &
 pids="$! $pids"
fi
for i in {1..150};do
 test -s "$gate/peer" && break
 test ! -e "$gate/stop" || exit 1
 sleep .4
done
peer=$(cat "$gate/peer")
[[ "$peer" =~ ^[a-f0-9]{64}$ ]] || exit 1
if [[ "$role" = host ]];then
 if [[ ${RIOX_STREAM_BENCH:-} == new ]];then
   bench=virtual/stream_bench
   "$bench" host "$SRVX_ENDPOINT" "$peer"
   exit
 fi
 virtual/real_test host "$peer" "$label" "$work" &
 server=$!;pids="$! $pids"
 for i in {1..200};do test ! -e "$gate/stop" || exit 0; kill -0 "$server";sleep .4;done
 exit 1
else
 virtual/real_test view "$peer" "$label" "$work"
fi
