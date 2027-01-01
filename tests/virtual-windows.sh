#!/bin/bash
# Cross-VM receiver probe. Uses only outbound connections from Windows.
set -eu
umask 077
dir=$1
[[ "$dir" =~ ^/var/tmp/riox\.[a-zA-Z0-9]+$ ]] || exit 1
guest(){ prlctl exec 'Ubuntu Linux' "runuser -u catball -- bash -c 'cd $dir && $1'"; }
gate=virtual-win-$$
exchange=$(mktemp -d build-win/virtual-XXXXXX)
finish(){
 guest "touch $gate/stop" >/dev/null || guest "touch $gate/stop" >/dev/null || :
 wait || :
 tail -55 "$exchange/linux.log"
 tail -26 "$exchange/win.log" || :
 grep -q "virtual session stopped cleanly" "$exchange/linux.log" || exit 1
 rm -rf "$exchange"
}
trap finish EXIT
guest "${RIOX_GUEST_ENV:-} bash riox/tests/virtual-guest.sh $gate full" >"$exchange/linux.log" 2>&1 &
sleep 5
guest "cat $gate/invite" >"$exchange/invite"
if [[ ${RIOX_GUEST_ENV:-} == *RIOX_TEST_PULSE=1* ]];then touch "$exchange/audio";fi
touch "$exchange/virtual-viewer" "$exchange/launch"
root='Z:\Workspace\cirnobox'
prlctl exec 'Windows 11' --current-user cmd.exe /c "$root\riox\build-win\winrun.exe $root ${exchange##*/}" >"$exchange/win.log" 2>&1 &
job=$!
for i in {1..180};do
 test ! -s "$exchange/peer" || break
 kill -0 "$job" || exit 1
 sleep .2
done
id=$(cat "$exchange/peer")
[[ "$id" =~ ^[a-f0-9]{64}$ ]] || exit 1
guest "echo $id >$gate/peer"
sleep 2
touch "$exchange/ready"
wait "$job"
grep -q 'close OK' "$exchange/win.log"
