#!/bin/bash
set -eu
cd "$(dirname "$0")"
./build.sh --rerun-tasks "$@"
out="$PWD/../build/android"
mkdir -p "$out"
cp build/outputs/apk/debug/Riox-debug.apk "$out/Riox-android-arm64-debug.apk"
(cd magisk && zip -q -X "$out/Riox-magisk.zip" module.prop service.sh)
(cd "$out" && shasum -a 256 Riox-android-arm64-debug.apk Riox-magisk.zip > SHA256SUMS)
