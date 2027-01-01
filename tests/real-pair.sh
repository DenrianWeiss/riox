#!/bin/bash
# Run on macOS from riox/. The Windows source requires the temporary
# per-program firewall rule explicitly enabled by RX_TEST_FIREWALL.
set -eu
src=$1
dst=$2
dir=$3
[[ $dir =~ ^/var/tmp/riox\.[a-zA-Z0-9]+$ && $src != "$dst" ]] || exit 1
umask 077
label=RioxLab-$$
gate=real-$$
bin=${RIOX_BUILD_DIR:-build}
ctl=../srvx/build/srvxctl
work=$(mktemp -d /private/tmp/riox-real-XXXXXXXX)
exchange=$(mktemp -d build-win/real-XXXXXXXX)
guest(){ prlctl exec 'Ubuntu Linux' "runuser -u catball -- bash -c 'cd $dir && $1'"; }
fw(){ prlctl exec 'Windows 11' netsh.exe advfirewall firewall "$@"; }
pids="" rule="" linux="" win=""
finish(){
 result=$?
 set +e
 if [[ -n $rule ]];then
   fw delete rule "name=$rule" || fw delete rule "name=$rule" || result=1
   fw show rule "name=$rule" && result=1
 fi
 touch "$exchange/done"
 for pid in $pids;do kill "$pid" 2>/dev/null;done
 if [[ -n $linux ]];then guest "touch $gate/stop" 2>/dev/null || :;fi
 wait
 for f in "$work"/{mac,win,linux}.log;do
   if test -s "$f";then grep -v -E 'OpenH264|^\[.*ERROR:|^\[.*WARNING:' "$f"|tail -16;fi
 done
 rm -rf "$work" "$exchange"
 exit "$result"
}
trap finish EXIT
echo "$src -> $dst  $label"
expected="SUMMARY render=1 input=1 file=1"
denial=""
if [[ -n ${RIOX_STREAM_BENCH:-} ]];then
 [[ $src == linux && $dst == mac && $RIOX_STREAM_BENCH == new ]] || exit 1
 denial="RIOX_STREAM_BENCH=$RIOX_STREAM_BENCH"
fi
if [[ ${RIOX_TEST_DENY:-0} == 1 ]];then
 [[ $src == linux && $dst == mac ]] || exit 1
 denial="RIOX_TEST_DENY=1 RIOX_HEADLESS=1"
 expected="DENIED OK"
fi
if [[ $src == linux || $dst == linux ]];then
 role=view; if [[ $src == linux ]];then role=host;fi
 guest "$denial RIOX_LINUX_SRVXD=${RIOX_LINUX_SRVXD:-riox/build/vm/srvxd} LD_LIBRARY_PATH=$dir/virtual-deps/files/usr/lib/aarch64-linux-gnu xvfb-run -a bash riox/tests/real-linux.sh $gate $label $role" >"$work/linux.log" 2>&1 &
 linux=$!
fi
export RIOX_TEST_SYNC=1 XDG_CONFIG_HOME=$work/conf XDG_CONFIG_DIRS=$work/etc SRVX_ENDPOINT=$work/mac.sock TMPDIR=$work
if [[ $src == mac || $dst == mac ]];then
 "${RIOX_MAC_SRVXD:-../srvx/build/srvxd}" --no-discovery --allow-multiple --listen 10.211.55.2:0 --data-dir "$work/node" --endpoint "$SRVX_ENDPOINT" >"$work/node.log" 2>&1 &
 pids="$!";sleep 1
fi
if [[ -n $linux ]];then
 for i in {1..15};do
   sleep 1
   guest "test -s $gate/invite && cat $gate/invite" >"$exchange/invite" && break
   kill -0 "$linux"
 done
 test -s "$exchange/invite"
else
 "$ctl" init >/dev/null
 "$ctl" invite >"$exchange/invite"
fi
if [[ $src == win || $dst == win ]];then
 role=view; if [[ $src == win ]];then role=host;fi
 root='Z:\Workspace\cirnobox'
 prlctl exec 'Windows 11' --current-user cmd.exe /c "$root\riox\build-win\winrun.exe $root ${exchange##*/} $label $role" >"$work/win.log" 2>&1 &
 win=$!
 await_file(){ for i in {1..160};do if test -s "$exchange/$1";then return;fi;kill -0 "$win";sleep .15;done;exit 1; }
 await_file listener
 if [[ $src == win && ${RX_TEST_FIREWALL:-} == 1 ]];then
   read -r folder port <"$exchange/listener"
   [[ "$folder" =~ ^riox-test-[0-9]+$ && "$port" =~ ^[0-9]+$ ]] || exit 1
   program="C:\Users\catball\AppData\Local\Temp\\$folder\srvxd-arm64.exe"
   rule="Riox-$folder"
   for protocol in UDP TCP;do
     add_rule(){ fw add rule "name=$rule" dir=in action=allow "program=$program" "protocol=$protocol" "localport=$port" localip=10.211.55.3 remoteip=10.211.55.2,10.211.55.4; }
     add_rule || add_rule || add_rule
   done
 fi
 touch "$exchange/launch"
 await_file peer
 id=$(cat "$exchange/peer")
 peer=$id
else
 "$ctl" join "$(tr -d '\r' < "$exchange/invite")"
 id=$("$ctl" devices|awk '$4=="self"{print $1}')
 peer=$("$ctl" devices|awk '$4!="self"{print $1;exit}')
fi
[[ "$id" =~ ^[a-f0-9]{64}$ && "$peer" =~ ^[a-f0-9]{64}$ ]] || exit 1
if [[ $src == mac ]];then
 sed "s/LABEL/$label/g" tests/real.html >"$work/window.html"
 "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" --user-data-dir="$work/profile" --no-first-run --no-default-browser-check --disable-background-networking --disable-sync --window-size=840,590 --app="file://$work/window.html" >"$work/chrome.log" 2>&1 &
 pids="$! $pids"
 "$bin/real_test" host "$peer" "$label" "$work" >"$work/mac.log" 2>&1 &
 pids="$! $pids"
fi
if [[ $src == win ]];then touch "$exchange/ready";sleep 3;fi
if [[ -n $linux ]];then guest "echo $id >$gate/peer" || guest "echo $id >$gate/peer";fi
if [[ -n ${RIOX_STREAM_BENCH:-} ]];then
 sleep 1
 bench="$bin/stream_bench"
 "$bench" view "$SRVX_ENDPOINT" "$peer"
 wait "$linux"; linux=""
 exit 0
fi
case $dst in
mac) "$bin/real_test" view "$peer" "$label" "$work" >"$work/mac.log" 2>&1;grep -q "$expected" "$work/mac.log";;
linux) wait "$linux";linux="";grep -q 'SUMMARY render=1 input=1 file=1' "$work/linux.log";;
win) touch "$exchange/ready";wait "$win";grep -q 'SUMMARY render=1 input=1 file=1' "$work/win.log";;
esac
