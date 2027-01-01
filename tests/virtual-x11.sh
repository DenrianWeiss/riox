#!/usr/bin/env bash
# Run in the Linux test tree. B is a private Xvfb server, A is the viewer.
set -eu
work=$(mktemp -d)
export HOME=$work XDG_CONFIG_HOME=$work/conf XDG_CONFIG_DIRS=$work/etc XDG_RUNTIME_DIR=$work
unset WAYLAND_DISPLAY WAYLAND_SOCKET DISPLAY DBUS_SESSION_BUS_ADDRESS
export QT_QPA_PLATFORM=xcb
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
mkdir "$work/tools"
cp build/riox_target "$work/tools/riox_target"
for mode in windows full readonly; do
  export SRVX_ENDPOINT=$work/B.sock
  args=(--trust "$a" --allow-launch --app-dir "$work/tools")
  case $mode in
    windows) args+=(--deny-title Hidden);;
    full) args+=(--backend x11 --full-output);;
    readonly) args=(--trust-view-only "$a");;
  esac
  run "$mode" "$bin" virtual --size 1600x900 --codec zstd "${args[@]}"
  server=$!
  for i in {1..70}; do
    grep -q 'Sharing application windows' "$work/$mode.log" && break
    kill -0 "$server" || exit 1
    sleep .1
  done
  display=$(sed -n 's/^Virtual X11 DISPLAY=\(:[0-9]*\) .*/\1/p' "$work/$mode.log")
  auth=$(sed -n 's/^Virtual X11 .* XAUTHORITY=//p' "$work/$mode.log")
  test -s "$auth"
  [[ $display =~ ^:[0-9]+$ ]]
  if DISPLAY=$display XAUTHORITY=/dev/null xprop -root >/dev/null 2>&1; then exit 1; fi
  export SRVX_ENDPOINT=$work/A.sock
  if [[ $mode = readonly ]]; then
    run sample env DISPLAY="$display" XAUTHORITY="$auth" build/riox_target
    build/media_probe "$b" readonly
  else
    if [[ $mode = windows ]];then
      run hidden env DISPLAY="$display" XAUTHORITY="$auth" build/riox_target RioxHidden
      sleep .3
    fi
    # The app service registers separately from the window publisher.
    file=
    for attempt in {1..40}; do
      root=$("$bin" browse "$b" 2>>"$work/lookup.log" | cut -f1)
      if [[ -n $root ]]; then
        file=$("$bin" browse "$b" "$root" 2>>"$work/lookup.log" | cut -f1)
        [[ -z $file ]] || break
      fi
      sleep .15
    done
    test -n "$file"
    "$bin" open-entry "$b" "$file"
    build/media_probe "$b" observe
    if [[ $mode = full ]]; then
      run mirror env DISPLAY="$display" XAUTHORITY="$auth" build/riox_target LoopSentinel -name org.cirnobox.riox.remote.test
      mirror=$!
      sleep .5
      kill -0 "$mirror"
      build/media_probe "$b" xblocked
      kill "$mirror"
      wait "$mirror" || :
      sleep .4
      build/media_probe "$b" xfull
    else
      build/media_probe "$b"
    fi
  fi
  kill "$server"
  wait "$server"
  test ! -e "$auth"
  test ! -S "/tmp/.X11-unix/X${display#:}"
  echo "X11 $mode cleanup OK"
done
