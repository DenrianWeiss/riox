#!/usr/bin/env bash
# Isolated guest side of the Parallels test. No connection to GNOME/X11.
set -eu
gate=$1
[[ $gate =~ ^virtual-(test|win)-[0-9]+$ ]] || exit 1
umask 077
mkdir "$gate"
work=$(mktemp -d)
export TMPDIR=$work LANG=C.UTF-8 HOME=$work XDG_RUNTIME_DIR=$work XDG_CONFIG_HOME=$work/c XDG_CONFIG_DIRS=$work/etc
unset DISPLAY WAYLAND_DISPLAY WAYLAND_SOCKET DBUS_SESSION_BUS_ADDRESS
export SRVX_ENDPOINT=$work/srvx.sock QT_QPA_PLATFORM=wayland
pids=""
if [[ -n ${RIOX_TEST_PULSE:-} ]];then
  pa=$PWD/audio-deps/files/usr
  export LD_LIBRARY_PATH=$pa/lib/aarch64-linux-gnu/pulseaudio:$pa/lib/pulse-17.0+dfsg1/modules:$LD_LIBRARY_PATH
  export PULSE_SERVER=unix:$work/audio
  "$pa/bin/pulseaudio" -n --daemonize=no --exit-idle-time=-1 --disable-shm --use-pid-file=no -p "$pa/lib/pulse-17.0+dfsg1/modules" -L "module-native-protocol-unix socket=$work/audio auth-anonymous=1" -L "module-null-sink sink_name=isolated rate=48000" >"$work/pa.log" 2>&1 &
  pids=$!
  sleep 1
  if ! test -S "$work/audio";then tail "$work/pa.log";kill $pids || :;exit 1;fi
fi
cleanup(){
 result=$?
 if [[ -n ${server:-} ]];then
   kill "$server" 2>/dev/null || :
   wait "$server" || result=1
   if [[ -e "$work/riox-test" ]];then result=1;fi
   if [[ $result == 0 ]];then echo "virtual session stopped cleanly";fi
 fi
 kill $pids 2>/dev/null || :
 wait || :
 rm -rf "$work" "$gate"
 exit "$result"
}
trap cleanup EXIT
riox/build/vm/srvxd --no-discovery --allow-multiple --listen "${GUEST_IP:-10.211.55.4}:0" --data-dir "$work/node" --endpoint "$SRVX_ENDPOINT" &
pids="$! $pids"
sleep 1
build/srvx/srvxctl init >/dev/null
build/srvx/srvxctl invite >"$gate/invite"
for i in {1..120};do
 test -s "$gate/peer" && break
 test ! -f "$gate/stop" || exit 1
 sleep .4
done
peer=$(cat "$gate/peer")
[[ "$peer" =~ ^[a-f0-9]{64}$ ]] || exit 1
options=(--deny-title Hidden)
names=(RioxHidden Other RioxTest)
if [[ ${2:-} == full ]];then options=(--full-output); names=(Other RioxTest);fi
"${RIOX_DAEMON:-build/rioxd}" virtual --socket riox-test --size 1600x900 --trust "$peer" "${options[@]}" --codec h264 &
server=$!

sleep .6
test -S "$work/riox-test"
export WAYLAND_DISPLAY=riox-test
for name in "${names[@]}"; do
 "${RIOX_TARGET:-build/riox_target}" "$name" &
 pids="$! $pids"
 sleep .25
done
for i in {1..480};do
 test ! -f "$gate/stop" || exit 0
 kill -0 "$server" || exit 1
 sleep .35
done
