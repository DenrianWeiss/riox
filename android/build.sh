#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
: "${ANDROID_HOME:?Set ANDROID_HOME}"
: "${ANDROID_NDK_HOME:?Set ANDROID_NDK_HOME}"
arch=arm64-v8a
host=$(uname -s | tr '[:upper:]' '[:lower:]')-x86_64
out="$PWD/build/libs/$arch"
mkdir -p "$out"
export GOCACHE="$PWD/build/gocache"
(cd network && GOOS=android GOARCH=arm64 CGO_ENABLED=1 CC="$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/$host/bin/aarch64-linux-android30-clang" go build -mod=mod -buildmode=c-shared -ldflags="-s -w -extldflags=-Wl,-z,max-page-size=16384" -o "$out/libsrvxnode.so" .)
args=()
for dep in zstd rxflac opus; do
  src="${RIOX_SOURCES:-$HOME/Library/Caches/cirnobox/riox/sources}/$dep"
  if test -d "$src"; then args+=("-DFETCHCONTENT_SOURCE_DIR_$(echo "$dep"|tr '[:lower:]' '[:upper:]')=$src");fi
done
cmake -S . -B build/native -G Ninja -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake" -DANDROID_ABI=$arch -DANDROID_PLATFORM=android-30 -DANDROID_STL=c++_static -DCMAKE_BUILD_TYPE=Release "${args[@]}"
cmake --build build/native --target riox_core -j 6
if [[ "${1:-}" != native ]];then
 gradle --no-daemon assembleDebug "$@"
fi
