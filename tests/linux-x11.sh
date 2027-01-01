#!/bin/bash
# Run with an installed Linux bin directory, in an isolated Xvfb display.
set -euo pipefail
daemon=$(realpath "${1:?pass the Linux bin directory}/rioxd")
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
# Deliberately omit both optional backends.
cp "$daemon" "$tmp/rioxd"
cd "$tmp"
unset WAYLAND_DISPLAY
export XDG_SESSION_TYPE=x11 HOME=$tmp
xvfb-run -a bash -eu <<'X11'
openbox >wm.log 2>&1 &
wm=$!
trap 'kill "$wm" 2>/dev/null || true' EXIT
for i in {1..50}; do
    if xprop -root _NET_SUPPORTING_WM_CHECK | grep -q 'window id'; then
        break
    fi
    sleep 0.1
done
xprop -root _NET_SUPPORTING_WM_CHECK | grep -q 'window id' || { cat wm.log; exit 1; }
xmessage -title RioxX11Fixture "X11 capture test" &
client=$!
trap 'kill "$client" "$wm" 2>/dev/null || true' EXIT
for i in {1..50}; do
    if xprop -name RioxX11Fixture -f _NET_WM_PID 32c -set _NET_WM_PID "$client" 2>/dev/null; then
        LD_DEBUG=libs ./rioxd windows >windows.txt 2>loader.log || { cat loader.log; exit 1; }
        if grep -F RioxX11Fixture windows.txt; then
            if grep -E 'lib(portal|wlroots|pipewire)|riox-(portal|virtual)\.so' loader.log; then
                exit 1
            fi
            WAYLAND_DISPLAY='' ./rioxd windows | grep -F RioxX11Fixture
            # A Wayland session must never silently capture XWayland.
            if WAYLAND_DISPLAY=wayland-test ./rioxd windows 2>wayland.log; then
                exit 1
            fi
            grep -F riox-portal.so wayland.log
            exit 0
        fi
    fi
    sleep 0.1
done
cat wm.log windows.txt
exit 1
X11
