#!/bin/bash
# Run a freshly extracted distribution without the user's desktop or config.
# Optional second argument: user-mode emulator wrapper for the target ABI.
set -euo pipefail
pkg=$(realpath "${1:?extracted package root}")
runner=()
if [[ -n ${2:-} ]]; then runner=("$(realpath "$2")"); fi
srvx=$(realpath "$(dirname "$0")/../../srvx")
tmp=$(mktemp -d)
pids=()
cleanup(){
    for pid in "${pids[@]}"; do kill "$pid" 2>/dev/null || :; done
    wait || :
    rm -rf "$tmp"
}
trap cleanup EXIT
cd "$tmp"
unset LD_LIBRARY_PATH LD_PRELOAD DISPLAY WAYLAND_DISPLAY WAYLAND_SOCKET DBUS_SESSION_BUS_ADDRESS
export HOME=$tmp XDG_RUNTIME_DIR=$tmp XDG_CONFIG_HOME=$tmp/config XDG_CONFIG_DIRS=$tmp/etc
export LANG=C.UTF-8 SRVX_ENDPOINT=$tmp/server.sock
start(){
    local exe=$1; shift
    "${runner[@]}" "$pkg/bin/$exe" "$@" >"$exe.log" 2>&1 &
    pid=$!
    pids+=("$pid")
}
await_socket(){
    for i in {1..150}; do
        if [[ -S $1 ]]; then return; fi
        kill -0 "$pid" 2>/dev/null || break
        sleep .1
    done
    cat ./*.log
    exit 1
}
cc -pthread -I"$srvx/include" "$srvx/client/srvxc.c" "$srvx/client/srvxctl.c" -o ctl
start srvxd --allow-multiple --no-discovery --listen 127.0.0.1:0 --endpoint "$SRVX_ENDPOINT" --data-dir "$tmp/data"
await_socket "$SRVX_ENDPOINT"
peer=$(./ctl --endpoint "$SRVX_ENDPOINT" init | cut -f2)
start rioxd virtual --socket test-output --trust "$peer"
await_socket "$tmp/test-output"
host=$pid
export QT_QPA_PLATFORM=offscreen
start Riox
sleep 3
for p in "${pids[@]}"; do kill -0 "$p" || { cat ./*.log; exit 1; }; done
grep -F 'Sharing application windows' rioxd.log || { cat rioxd.log; exit 1; }
for lib in libwlroots-0.19.so libseat.so.1 libliftoff.so.0 libxcb-composite.so.0 libxcb-errors.so.0 libxcb-ewmh.so.2; do
    grep -Fq " $pkg/lib/$lib" "/proc/$host/maps" || { echo "Not loaded from package: $lib"; exit 1; }
done
echo 'Manager, network service, virtual output and six bundled libraries OK'
