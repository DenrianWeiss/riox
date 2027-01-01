#!/bin/sh
# Exercise the GUI's startup path in a private profile, never a real network.
set -eu
probe=$1
helper=$2
work=$(mktemp -d /tmp/riox-net.XXXXXXXX)
export HOME=$work XDG_CONFIG_HOME=$work/config XDG_CONFIG_DIRS=$work/etc
export XDG_DATA_HOME=$work/data XDG_RUNTIME_DIR=$work/run
unset SRVX_ENDPOINT
mkdir -p "$work/run" "$work/config/srvx" "$work/bin"
cat >"$work/config/srvx/srvx.toml" <<CONF
listen = "127.0.0.1:0"
no_discovery = true
CONF
export TEST_NET_HELPER="$helper"
cat >"$work/bin/srvxd" <<'RUN'
#!/bin/sh
echo $$ >>"$HOME/pids"
exec "$TEST_NET_HELPER"
RUN
chmod 700 "$work/bin/srvxd"
stop() {
  if test -s "$work/pids";then
    pid=$(tail -1 "$work/pids")
    kill "$pid" 2>/dev/null || :
    for i in $(seq 1 50);do
      kill -0 "$pid" 2>/dev/null || break
      sleep .05
    done
    : >"$work/pids"
  fi
}
cleanup(){ stop; rm -rf "$work"; }
trap cleanup EXIT
for socket in "$work/run/srvx.sock" "$work/other.sock";do
  "$probe" "$work/bin"
  test -S "$socket"
  "$probe" "$work/bin"
  "$probe" "$work/missing"
  test "$(wc -l <"$work/pids")" -eq 1
  SRVX_ENDPOINT="$socket" "$probe" "$work/missing"
  stop
  echo "endpoint = \"$work/other.sock\"" >>"$work/config/srvx/srvx.toml"
done
if "$probe" "$work/missing";then exit 1;fi
echo 'startup, reuse, configured endpoint and missing helper OK'
