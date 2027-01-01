#!/usr/bin/env bash
# Run on the Mac from riox/, after syncing sources and building the VM tree.
set -eu
dir=$1
bin=${RIOX_BUILD_DIR:-build}
[[ "$dir" =~ ^/var/tmp/riox\.[a-zA-Z0-9]+$ ]] || exit 1
gate=virtual-test-$$
guest(){ prlctl exec 'Ubuntu Linux' "runuser -u catball -- bash -c 'cd $dir && $1'"; }
work=$(mktemp -d /tmp/riox-virtual.XXXXXXXX)
export XDG_CONFIG_HOME=$work/conf XDG_CONFIG_DIRS=$work/etc SRVX_ENDPOINT=$work/test.sock
pids=""
finish(){
 for pid in $pids;do kill "$pid" 2>/dev/null || :;done
 guest "touch $gate/stop" >/dev/null || guest "touch $gate/stop" >/dev/null || :
 wait || :
 tail -20 "$work/guest"
 grep -q "virtual session stopped cleanly" "$work/guest" || exit 1
 rm -rf "$work"
}
trap finish EXIT
mode=windows
if [[ ${2:-} = full ]];then mode=full;fi
guest "${RIOX_GUEST_ENV:-} bash riox/tests/virtual-guest.sh $gate $mode" >"$work/guest" 2>&1 &
job=$!
start(){
 ../srvx/build/srvxd --no-discovery --allow-multiple --listen "${HOST_IP:-10.211.55.2}:0" --data-dir "$work/data" --endpoint "$SRVX_ENDPOINT" >"$work/log" 2>&1 &
 daemon=$!
 pids="$daemon $pids"
}
start
sleep 4
kill -0 "$job"
invite=$(guest "cat $gate/invite"|tr -d '\r')
../srvx/build/srvxctl join "$invite"
id=$(../srvx/build/srvxctl devices|awk '$4=="self"{print $1}')
peer=$(../srvx/build/srvxctl devices|awk '$4!="self"{print $1;exit}')
[[ "$id" =~ ^[a-f0-9]{64}$ && "$peer" =~ ^[a-f0-9]{64}$ ]] || exit 1
guest "echo $id >$gate/peer"
sleep 2
if [[ ${2:-} == sync ]];then
 TMPDIR="$work" "$bin/sync_mac_test" "$peer" "$work"
 exit
fi
if [[ $mode == full ]];then
 "$bin/media_probe" "$peer" full
 exit
fi
RIOX_TEST_PASTEBOARD=org.cirnobox.test.recovery "$bin/virtual_mac_test" "$peer" "$work/ready" &
viewer=$!
pids="$viewer $pids"
for i in {1..100};do
 test -s "$work/ready" && break
 kill -0 "$viewer" || exit 1
 sleep .2
done
test -s "$work/ready"
sleep .5
kill "$daemon"
wait "$daemon" || :
pids="$viewer"
sleep 3
start
wait "$viewer"
pids="$daemon"
"$bin/media_probe" "$peer"
