#!/bin/bash
set -eu
work=$(mktemp -d /tmp/riox-test-XXXXXXXX)
export HOME=$work XDG_CONFIG_HOME=$work/c XDG_CONFIG_DIRS=$work/etc XDG_RUNTIME_DIR=$work/run
mkdir -m700 "$XDG_RUNTIME_DIR"
pids=""
trap 'rc=$?; if ((rc));then tail -n 10 "$work"/*.log; fi; kill $pids 2>/dev/null || :; wait || :; rm -rf "$work"' EXIT
run(){ local name=$1;shift; "$@" >"$work/$name.log" 2>&1 & pids="$! $pids"; }
ctl(){ local node=$1;shift; build/srvx/srvxctl --endpoint "$work/$node.sock" "$@"; }
run wm openbox
sleep .6
run target build/riox_target
run hidden build/riox_target RioxHidden
for n in A B;do
run "$n" riox/build/vm/srvxd --no-discovery --allow-multiple --listen 127.0.0.1:0 --data-dir "$work/$n" --endpoint "$work/$n.sock" --name "$n"
done
sleep 1
a=$(ctl A init | cut -f2)
ctl B join "$(ctl A invite)"
b=$(ctl B devices | awk '$4=="self"{print $1}')
export SRVX_ENDPOINT=$work/B.sock
build/rioxd windows
mode=()
if [ "${2:-}" = readonly ];then mode+=(--view-only);fi
run share build/rioxd share "${mode[@]}" --trust "$a" --deny-title Hidden --codec "${1:-auto}"
sleep .5
export SRVX_ENDPOINT=$work/A.sock
if [ "${2:-}" = ime ];then
  xvfb-run -a build/qt_view_test "$b"
  exit
fi
if [ "${2:-}" = gui ];then
  SRVX_ENDPOINT=$work/B.sock run apps build/riox_mock "$a"
  export RIOX_MOCK_LOG=$work/apps.log
  xvfb-run -a bash -eu <<'VIEWER'
openbox >/dev/null 2>&1 &
wm=$!
sleep .5
build/Riox &
viewer=$!
trap 'kill "$viewer" "$wm" 2>/dev/null || :; wait || :' EXIT
sleep 1
w=$(xdotool search --onlyvisible --name '^Riox$'|head -1)
test -n "$w"
xdotool windowactivate "$w" key alt+F4
sleep .3
build/Riox
sleep .3
xdotool search --onlyvisible --name '^Riox$'
build/Riox --launcher
sleep .5
xdotool key Return
sleep .4
grep 'opened editor' "$RIOX_MOCK_LOG"
eval "$(xdotool getwindowgeometry --shell "$w")"
xdotool windowactivate "$w" mousemove --window "$w" "$((WIDTH-65))" 42 click 1
sleep 1
view=$(xdotool search --name 'RioxTest.*—'|head -1)
xdotool windowactivate "$view" mousemove --window "$view" 210 150 click 1
sleep .6
xdotool getwindowname "$view" |grep 'RioxTest click'
xdotool key a
sleep .6
xdotool getwindowname "$view" |grep 'RioxTest key'
xdotool key alt+F4
sleep 1
test -z "$(xdotool search --name 'RioxTest.*—' || :)"
VIEWER
  test -z "$(xdotool search --name '^RioxTest' || :)"
else
  if [ "${2:-}" = readonly ];then
    build/media_probe "$b" readonly
    xdotool search --name '^RioxTest$' getwindowname
    exit
  fi
  build/media_probe "$b"
  test -z "$(xdotool search --name '^RioxTest' || :)"
fi
