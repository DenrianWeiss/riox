#!/bin/bash
# Run from riox. Pass the guest test tree for Linux, omit for macOS.
set -eu
umask 077
dir=${1:-}
[[ -z "$dir" || "$dir" =~ ^/var/tmp/riox\.[a-zA-Z0-9]+$ ]] || exit 1
guest(){ prlctl exec 'Ubuntu Linux' "runuser -u catball -- bash -c 'cd $dir && $1'"; }
tmp=$(mktemp -d /tmp/riox-vm-XXXXXXXX)
exchange=$(mktemp -d build-win/session-XXXXXXXX)
pids=""
rule=""
fw(){ prlctl exec 'Windows 11' netsh.exe advfirewall firewall "$@"; }
finish(){
  if [ -n "$rule" ];then
    fw delete rule "name=$rule" || echo "Check $rule manually" >&2
    fw show rule "name=$rule" || :
  fi
  touch "$exchange/done"
  for pid in $pids;do kill "$pid" 2>/dev/null || :; done
  if [ -n "$dir" ];then guest "touch session-stop" >/dev/null || :;fi
  wait || :
  tail -15 "$tmp/win.log" || :
  rm -rf "$tmp" "$exchange"
}
trap finish EXIT
if [ -n "$dir" ];then
  guest "xvfb-run -a bash riox/tests/guest-source.sh" >"$tmp/guest" 2>&1 &
  sleep 4
  guest "cat vm-invitation" > "$exchange/invite"
else
  export SRVX_ENDPOINT="$tmp/test.sock" XDG_CONFIG_HOME="$tmp/conf" XDG_CONFIG_DIRS="$tmp/etc"
  ../srvx/build/srvxd --no-discovery --allow-multiple --listen 10.211.55.2:0 --data-dir "$tmp/data" --endpoint "$SRVX_ENDPOINT" >"$tmp/log" 2>&1 &
  pids="$!"
  sleep 1
  ../srvx/build/srvxctl init >/dev/null
  ../srvx/build/srvxctl invite >"$exchange/invite"
fi
root='Z:\Workspace\cirnobox'
prlctl exec 'Windows 11' --current-user cmd.exe /c "$root\riox\build-win\winrun.exe $root ${exchange##*/}" >"$tmp/win.log" 2>&1 &
job=$!
await_file(){
 for i in {1..150};do
  if [ -s "$exchange/$1" ];then return;fi
  kill -0 "$job" || exit 1
  sleep .2
 done
 exit 1
}
await_file listener
if [ "${RX_TEST_FIREWALL:-}" = 1 ];then
  read -r folder port <"$exchange/listener"
  [[ "$folder" =~ ^riox-test-[0-9]+$ && "$port" =~ ^[0-9]+$ ]] || exit 1
  program="C:\Users\catball\AppData\Local\Temp\\$folder\srvxd-arm64.exe"
  rule="Riox-$folder"
  for protocol in UDP TCP;do
    fw add rule "name=$rule" dir=in action=allow "program=$program" "protocol=$protocol" "localport=$port" localip=10.211.55.3 remoteip=10.211.55.2,10.211.55.4
  done
  fw show rule "name=$rule" verbose >"$tmp/rules.log"
fi
touch "$exchange/launch"
await_file peer
id=$(cat "$exchange/peer")
[[ "$id" =~ ^[a-f0-9]{64}$ ]] || exit 1
if [ "${RX_SOURCE_ONLY:-}" = 1 ];then
  touch "$exchange/source-only"
  if [ -n "$dir" ];then guest "echo $id >vm-allowed";fi
elif [ -n "$dir" ];then
  guest "echo $id >vm-allowed"
else
  build/riox_target.app/Contents/MacOS/riox_target &
  pids="$! $pids"
  build/rioxd share --trust "$id" --publish org.cirnobox.riox-test --codec h264 &
  pids="$! $pids"
fi
sleep 2
touch "$exchange/ready"
await_file source
if [ "${RX_RECEIVE_ONLY:-}" = 1 ];then exit 0;fi
if [ -n "$dir" ];then
  guest "SRVX_ENDPOINT=\$(cat vm-endpoint) build/media_probe $id"
else
  build/view_test "$id"
  build/media_probe "$id"
fi
