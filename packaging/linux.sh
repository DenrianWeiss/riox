#!/bin/bash
# Runs as the desktop user inside Ubuntu ARM64, in a fresh work directory.
set -euo pipefail
export LANG=C.UTF-8
cache=$HOME/.cache/riox-release
root=$PWD
jobs=${RIOX_JOBS:-4}
[[ $(uname -m) == aarch64 ]]
extract() {
    mkdir -p "$1"
    for deb in ./*.deb; do dpkg-deb -x "$deb" "$1"; done
    mv "$1" "$cache/$1"
}
if [[ ! -d $cache/native ]]; then
    mkdir arm-pkgs
    (cd arm-pkgs
     apt-get download libdrm-dev libinput-dev libliftoff0 libpixman-1-dev libseat1 libwlroots-0.19-dev libwlroots-0.19 libxcb-composite0 libxcb-errors0 libxcb-ewmh2 libxkbcommon-dev wayland-protocols libflac-dev libogg-dev libopus-dev libpulse-dev
     extract native)
fi
if [[ ! -f $cache/native/usr/lib/aarch64-linux-gnu/pkgconfig/libpipewire-0.3.pc ]]; then
    mkdir pw-pkgs
    (cd pw-pkgs
     apt-get download libpipewire-0.3-dev libspa-0.2-dev libpipewire-0.3-0t64
     for deb in ./*.deb; do dpkg-deb -x "$deb" "$cache/native"; done)
fi
if [[ ! -f $cache/native/usr/share/plasma-wayland-protocols/zkde-screencast-unstable-v1.xml ]]; then
    mkdir plasma-pkgs
    (cd plasma-pkgs
     apt-get download plasma-wayland-protocols
     dpkg-deb -x plasma-wayland-protocols*.deb "$cache/native")
fi
if [[ ! -d $cache/tools ]]; then
    mkdir tools-pkgs
    (cd tools-pkgs
     apt-get download binutils-x86-64-linux-gnu {cpp,g++,gcc}-15-x86-64-linux-gnu {libc6,libc6-dev,libgcc-15-dev,libgcc-s1,libstdc++-15-dev,libstdc++6,linux-libc-dev}-amd64-cross
     extract tools)
fi
if [[ ! -f $cache/sys/usr/lib/x86_64-linux-gnu/pkgconfig/libpipewire-0.3.pc ]]; then
    mkdir -p x64-pkgs/lists/partial
    (cd x64-pkgs
     touch status
     echo 'deb [arch=amd64 signed-by=/usr/share/keyrings/ubuntu-archive-keyring.gpg] https://mirrors.tuna.tsinghua.edu.cn/ubuntu resolute main universe' > sources.list
     aptx() {
        apt-get -o Dir::State::status="$PWD/status" -o APT::Architecture=amd64 -o Dir::Etc::sourcelist="$PWD/sources.list" -o Dir::Etc::sourceparts=- -o Dir::State::lists="$PWD/lists" -o Dir::Cache="$PWD" -o Acquire::Languages=none -o Acquire::Retries=2 "$@"
     }
     aptx update
     if [[ -d $cache/sys ]]; then
         aptx download libpipewire-0.3-dev libspa-0.2-dev libpipewire-0.3-0t64
         for deb in ./*.deb; do dpkg-deb -x "$deb" "$cache/sys"; done
     else
         mapfile -t packages < ../riox/packaging/amd64.packages
         aptx download "${packages[@]}"
         extract sys
     fi)
fi
(
    prefix=$cache/native/usr
    lib=$prefix/lib/aarch64-linux-gnu
    mkdir pw-pc
    for name in libpipewire-0.3 libspa-0.2; do
        sed "s|^prefix=/usr$|prefix=$prefix|" "$lib/pkgconfig/$name.pc" > "pw-pc/$name.pc"
    done
    export LD_LIBRARY_PATH=$lib PKG_CONFIG_PATH=$PWD/pw-pc:$lib/pkgconfig LIBRARY_PATH=$lib CPATH=$prefix/include:$prefix/include/opus PATH=$prefix/bin:$PATH
    cmake -S riox -B virtual -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF -DSRVX_BUILD_CTL=OFF -DRIOX_FETCH_CODECS=OFF -DRIOX_VIRTUAL=ON -DRIOX_BUNDLE_VIRTUAL_RUNTIME=ON -DRIOX_KDE_CAPTURE=ON -DRIOX_NETWORK_BINARY="$root/linux-arm64" -DCMAKE_PREFIX_PATH="$prefix"
    cmake --build virtual --target Riox rioxd -j "$jobs"
    cmake --install virtual --prefix "$root/arm"
)
mkdir -p cross x64/bin
cp -R arm/share x64/
cp -R arm/bin/badges x64/bin/
install -m755 linux-amd64 x64/bin/srvxd
(
    cd cross
    export TOOLS=$cache/tools SYS=$cache/sys
    export PATH=$TOOLS/usr/bin:$PATH LD_LIBRARY_PATH=$TOOLS/usr/lib/aarch64-linux-gnu
    export CC=x86_64-linux-gnu-gcc-15 CXX=x86_64-linux-gnu-g++-15 lib=$SYS/usr/lib/x86_64-linux-gnu
    export PKG_CONFIG_SYSROOT_DIR=$SYS PKG_CONFIG_LIBDIR=$lib/pkgconfig:$SYS/usr/share/pkgconfig
    make -s -j "$jobs" -f ../riox/packaging/linux-x64.mk
    for name in Riox rioxd riox-clipboard riox-icons riox-portal.so riox-virtual.so; do
        x86_64-linux-gnu-strip -o "../x64/bin/$name" "$name"
    done
)
for arch in arm x64; do
    if [[ $arch == arm ]]; then
        prefix=$cache/native/usr
        triplet=aarch64-linux-gnu
    else
        prefix=$cache/sys/usr
        triplet=x86_64-linux-gnu
    fi
    # Copy the real ELF under its SONAME, never a dangling sysroot symlink.
    while read -r soname package; do
        install -Dm644 "$prefix/lib/$triplet/$soname" "$arch/lib/$soname"
        install -Dm644 "$prefix/share/doc/$package/copyright" "$arch/share/riox/licenses/$package/copyright"
    done < riox/packaging/virtual-runtime.txt
    readelf -d "$arch/bin/riox-virtual.so" | grep -F '(RPATH)' | grep -F '[$ORIGIN/../lib]'
    for exe in rioxd Riox; do
        if readelf -d "$arch/bin/$exe" | grep -E 'NEEDED.*lib(portal|wlroots|pipewire)'; then
            echo "$exe unexpectedly requires Wayland capture libraries" >&2
            exit 1
        fi
    done
    tar --ignore-case --exclude="*.md" --exclude="*.mdx" --exclude="*.markdown" --exclude="*.mdown" --exclude="*.mkd" --exclude=".DS_Store" -C "$arch" -czf "linux-${arch/arm/arm64}.tar.gz" bin lib share
done
sha256sum linux-*.tar.gz
