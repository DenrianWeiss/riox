#!/bin/bash
# Called by package.command with an empty install directory.
set -euo pipefail
target=$1 cache=$2 stage=$3
build=$cache/$target
args=(-DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF -DRIOX_FRONTEND=ON)
case "$target" in
  macos-arm64) args+=(-DCMAKE_OSX_ARCHITECTURES=arm64 -DRIOX_METAL=ON) ;;
  windows-x64)
    args+=(-DCMAKE_SYSTEM_NAME=Windows -DCMAKE_SYSTEM_PROCESSOR=AMD64
      -DCMAKE_C_COMPILER=x86_64-w64-mingw32-gcc -DCMAKE_CXX_COMPILER=x86_64-w64-mingw32-g++
      -DCMAKE_RC_COMPILER=x86_64-w64-mingw32-windres) ;;
  windows-arm64)
    version=20261215
    name=llvm-mingw-$version-ucrt-macos-universal
    digest=b4351e7d29b9b0a706802a29e9006b0c617e06608d8d781d521d463c783bf46c
    if ! command -v aarch64-w64-mingw32-clang >/dev/null; then
      if [[ ! -x $cache/$name/bin/aarch64-w64-mingw32-clang ]]; then
        temp=$(mktemp -d "$cache/toolchain.XXXXXX")
        trap 'rm -rf "$temp"' EXIT
        curl -fLsS --retry 3 "https://github.com/mstorsjo/llvm-mingw/releases/download/$version/$name.tar.xz" -o "$temp/tool.tar.xz"
        (cd "$temp"; echo "$digest  tool.tar.xz" | shasum -a 256 -c -; tar xf tool.tar.xz)
        mv "$temp/$name" "$cache/"
      fi
      export PATH="$cache/$name/bin:$PATH"
    fi
    args+=(-DCMAKE_SYSTEM_NAME=Windows -DCMAKE_SYSTEM_PROCESSOR=ARM64
      -DCMAKE_C_COMPILER=aarch64-w64-mingw32-clang -DCMAKE_CXX_COMPILER=aarch64-w64-mingw32-clang++
      -DCMAKE_RC_COMPILER=aarch64-w64-mingw32-windres
      "-DCMAKE_CXX_FLAGS=-D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00") ;;
  *) exit 2 ;;
esac
if [[ $target == windows-* ]]; then
  args+=("-DRIOX_PUBLISHER=${RIOX_PUBLISHER:-}" "-DRIOX_IDENTITY_MSIX=${RIOX_IDENTITY_MSIX:-}" "-DRIOX_IDENTITY_VERSION=${RIOX_IDENTITY_VERSION:-1.0.0.0}")
fi
# Cache verified FetchContent sources once, with separate build trees per ABI.
for dep in zstd oh pyro opus rxflac; do
  if [[ -d $cache/sources/$dep ]]; then
    key=$(echo "$dep" | tr '[:lower:]' '[:upper:]')
    args+=("-DFETCHCONTENT_SOURCE_DIR_$key=$cache/sources/$dep")
  fi
done
cmake -S . -B "$build" -G Ninja "${args[@]}"
cmake --build "$build" --target Riox rioxd -j "$RIOX_JOBS"
cmake --install "$build" --prefix "$stage"
if [[ $target == macos-arm64 ]]; then
  app="$stage/Riox.app"
  # An incremental CMake build can leave helpers from previous releases.
  rm -f "$app/Contents/Helpers/RioxNetwork"
  mkdir -p "$app/Contents/Resources/Licenses"
  cp -R "$stage/share/riox/." "$app/Contents/Resources/Licenses/"
  bash packaging/sign-macos.sh "$app"
fi
