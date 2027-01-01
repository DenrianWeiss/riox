#!/bin/sh
# Two isolated loopback daemons. Exercise the actual permission checks and launch.
set -eu
cd "$(dirname "$0")/.."
bin=${SRVX_BUILD_DIR:-../srvx/build}
out=${RIOX_BUILD_DIR:-build}
tmp=$(mktemp -d /tmp/riox-browser.XXXXXXXX)
pids=""
cleanup(){ for pid in $pids;do kill "$pid" 2>/dev/null || :;wait "$pid" || :;done;rm -rf "$tmp"; }
trap cleanup EXIT
export XDG_CONFIG_HOME=$tmp/conf XDG_CONFIG_DIRS=$tmp/etc
ctl(){ node="$1";shift;"$bin/srvxctl" --endpoint "$tmp/$node.sock" "$@"; }
for name in A B;do
 "$bin/srvxd" --allow-multiple --listen 127.0.0.1:0 --no-discovery --name "$name" --data-dir "$tmp/$name" --endpoint "$tmp/$name.sock" >"$tmp/$name.log" 2>&1 &
 pids="$! $pids"
 n=0
 until ctl "$name" devices >/dev/null 2>&1;do n=$((n+1));test "$n" -lt 60;sleep .1;done
done
a=$(ctl A init|cut -f2)
ctl B join "$(ctl A invite)"
b=$(ctl B devices|awk '$4=="self"{print $1}')
export SRVX_ENDPOINT="$tmp/A.sock"
mkdir -p "$tmp/root/工具"
ln -s / "$tmp/root/escape"
if [ "$(uname)" = Linux ];then
 file="$tmp/root/工具/可执行 测试"
 printf '#!/bin/sh\ntouch "%s/started"\n' "$tmp" >"$file"
 cp "$file" "$tmp/root/工具/不可执行"
 chmod 700 "$file"
 cp -p "$file" "$tmp/root/工具/private"
else
 file="$tmp/root/工具/Example.app"
 cp -R "$out/riox_target.app" "$file"
fi
SRVX_ENDPOINT="$tmp/B.sock" "$out/rioxd" serve --trust "$a" --app-dir "$tmp/root" --deny private >"$tmp/service" 2>&1 &
pids="$! $pids"
sleep 1
browse(){ "$out/rioxd" browse "$b" "$@"; }
root=$(browse|cut -f1)
test -n "$root"
browse "$root" >"$tmp/list"
test "$(wc -l <"$tmp/list")" -eq 1
dir=$(cut -f1 "$tmp/list")
browse "$dir" >"$tmp/apps"
test "$(wc -l <"$tmp/apps")" -eq 1
app=$(cut -f1 "$tmp/apps")
if "$out/rioxd" open-entry "$b" "$dir" 2>/dev/null;then exit 1;fi
if [ "$(uname)" = Linux ];then
 "$out/rioxd" open-entry "$b" "$app"
 sleep .2;test -f "$tmp/started"
 chmod 600 "$file"
else
 mv "$file" "$tmp/moved.app"
fi
if "$out/rioxd" open-entry "$b" "$app" 2>/dev/null;then exit 1;fi
echo "Application browser OK"
