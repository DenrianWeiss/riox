#!/bin/sh
# Build only. Running the lock-screen probe requires a disposable desktop.
set -eu
src=$(CDPATH="" cd -- "$(dirname "$0")/.." && pwd)
: "${1:?Provide the output directory for this test build}"
mkdir -p "$1"
cd "$1"
protocols=${KDE_PROTOCOLS_DIR:-/usr/share/plasma-wayland-protocols}
for name in plasma-window-management zkde-screencast-unstable-v1; do
    wayland-scanner client-header "$protocols/$name.xml" "$name-client-protocol.h"
    wayland-scanner private-code "$protocols/$name.xml" "$name-protocol.c"
    "${CC:-cc}" $(pkg-config --cflags wayland-client) -c "$name-protocol.c"
done
"${CXX:-c++}" -std=c++17 -pthread -I. -I"$src/src" -I"$src/media" \
    "$src/kde/test-autocapture.cpp" "$src/media/kde_capture.cpp" \
    plasma-window-management-protocol.o zkde-screencast-unstable-v1-protocol.o \
    $(pkg-config --cflags --libs wayland-client gio-2.0) -o test-kde-auto
