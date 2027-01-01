#!/usr/bin/env bash
# Run in the Linux test tree. B is a private Wayland server, A is the viewer.
set -eu
work=$(mktemp -d)
export HOME=$work XDG_CONFIG_HOME=$work/conf XDG_CONFIG_DIRS=$work/etc XDG_RUNTIME_DIR=$work
unset WAYLAND_DISPLAY WAYLAND_SOCKET DISPLAY DBUS_SESSION_BUS_ADDRESS
export QT_QPA_PLATFORM=wayland
pids=""
cleanup(){
 rc=$?
 if ((rc)); then tail -n 25 -v "$work"/*.log || :;fi
 kill $pids 2>/dev/null || :
 wait || :
 rm -rf "$work"
}
trap cleanup EXIT
run(){ local log=$1;shift; "$@" >"$work/$log.log" 2>&1 & pids="$! $pids"; }
ctl(){ local n=$1;shift; build/srvx/srvxctl --endpoint "$work/$n.sock" "$@"; }
bin=${RIOX_DAEMON:-build/rioxd}
for n in A B;do
run "$n" "${SRVXD:-riox/build/vm/srvxd}" --no-discovery --allow-multiple --listen 127.0.0.1:0 --data-dir "$work/$n" --endpoint "$work/$n.sock" --name "$n"
done
sleep 1
a=$(ctl A init|cut -f2)
ctl B join "$(ctl A invite)"
b=$(ctl B devices|awk '$4=="self"{print $1}')
if [[ ${1:-} = mutual ]]; then
  run pubA env SRVX_ENDPOINT="$work/A.sock" "$bin" virtual --trust "$b" --socket test-a --codec zstd
  run pubB env SRVX_ENDPOINT="$work/B.sock" "$bin" virtual --trust "$a" --socket test-b --codec zstd
  sleep 1
  run localA env WAYLAND_DISPLAY=test-a build/riox_target LocalA
  run localB env WAYLAND_DISPLAY=test-b build/riox_target LocalB
  sleep .6
  run viewA env WAYLAND_DISPLAY=test-a SRVX_ENDPOINT="$work/A.sock" build/qt_view_test "$b" --mutual LocalB
  viewerA=$!
  run viewB env WAYLAND_DISPLAY=test-b SRVX_ENDPOINT="$work/B.sock" build/qt_view_test "$a" --mutual LocalA
  viewerB=$!
  wait "$viewerA"
  wait "$viewerB"
  cat "$work"/view{A,B}.log
  exit 0
fi
export SRVX_ENDPOINT=$work/B.sock
if "$bin" virtual --trust "$a" --full-output --deny-title Hidden;then exit 1;fi
args=(--deny-title Hidden)
if [[ ${1:-} = full ]];then args=(--full-output);fi
mkdir "$work/tools"
cp build/riox_target "$work/tools/riox_target"
run compositor "$bin" virtual --trust "$a" --socket riox-test --size 1600x900 --codec zstd --allow-launch --app-dir "$work/tools" "${args[@]}"
server=$!
sleep .6
test -S "$work/riox-test"
export WAYLAND_DISPLAY=riox-test
run hidden build/riox_target RioxHidden
run other build/riox_target Other
export SRVX_ENDPOINT=$work/A.sock
sleep .5
root=$("$bin" browse "$b"|cut -f1)
file=$("$bin" browse "$b" "$root"|cut -f1)
"$bin" open-entry "$b" "$file"
sleep .5
run mirror env RIOX_TEST_MIRROR=1 build/riox_target LoopSentinel
mirror=$!
sleep .4
kill -0 "$mirror"
if [[ ${1:-} = full ]];then
 "${PROBE:-build/media_probe}" "$b" full
else
 "${PROBE:-build/media_probe}" "$b" observe
 "${PROBE:-build/media_probe}" "$b"
fi
kill "$server"
wait "$server"
test ! -e "$work/riox-test"
echo "Wayland socket cleanup OK"
export SRVX_ENDPOINT=$work/B.sock
run readonly "$bin" virtual --trust-view-only "$a" --socket riox-test
server=$!
sleep .6
run sample build/riox_target
sleep .4
export SRVX_ENDPOINT=$work/A.sock
"${PROBE:-build/media_probe}" "$b" readonly
kill "$server"
wait "$server"
test ! -e "$work/riox-test"
