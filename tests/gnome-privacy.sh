#!/bin/bash
# The mock owns its name only on a private bus. No real desktop or seat needed.
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
g++ -std=c++17 -Imedia -x c++ - -o "$tmp/rioxd" $(pkg-config --cflags --libs gio-2.0) <<'CPP'
#include "gnome_privacy.hpp"
#include <cassert>
int main() {
  riox::GnomePrivacy p;
  assert(p.update(0, "test")==1);
  assert(p.update(2, "test")==2);
  assert(p.update(0, "test")==2);
  assert(p.update(1, "test")==1);
  assert(p.update(2, "test")==3);
  assert(p.update(2, "test")==3);
  assert(p.update(1, {})==0);
}
CPP
dbus-run-session -- /usr/bin/python3 - "$tmp/rioxd" <<'PY'
import os, sys, subprocess
from gi.repository import GLib, Gio
bus = Gio.bus_get_sync(Gio.BusType.SESSION, None)
name = 'org.cirnobox.Riox.Desktop1'
def query(method, who):
    return bus.call_sync('org.freedesktop.DBus','/org/freedesktop/DBus','org.freedesktop.DBus',
        method, GLib.Variant('(s)', (who,)), None, 0, 1000, None).unpack()[0]
bus.call_sync('org.freedesktop.DBus','/org/freedesktop/DBus','org.freedesktop.DBus',
    'RequestName',GLib.Variant('(su)', ('org.gnome.Shell',4)), None,0,1000,None)
xml = """<node><interface name="org.cirnobox.Riox.Gnome1">
<method name="Privacy"><arg type="u" direction="in"/><arg type="s" direction="in"/>
<arg type="u" direction="out"/></method></interface></node>"""
calls = []
def handle(conn, sender, path, iface, method, args, reply):
    assert sender == query('GetNameOwner',name)
    cmd, text = args.unpack()
    assert text == 'test'
    calls.append(cmd)
    reply.return_value(GLib.Variant('(u)', ([1,2,1,3][len(calls)-1],)))
bus.register_object('/org/cirnobox/Riox/Gnome1', Gio.DBusNodeInfo.new_for_xml(xml).interfaces[0], handle)
env = dict(os.environ, RIOX_ORIGINAL_DBUS_SESSION_BUS_ADDRESS=os.environ['DBUS_SESSION_BUS_ADDRESS'],
           DBUS_SESSION_BUS_ADDRESS='disabled:')
proc = subprocess.Popen([sys.argv[1]], env=env)
loop = GLib.MainLoop()
def poll():
    if proc.poll() is None:
        return True
    loop.quit()
    return False
GLib.timeout_add(20, poll)
GLib.timeout_add_seconds(6, loop.quit)
loop.run()
assert proc.wait(timeout=1)==0 and calls == [0,2,1,2], calls
assert not query('NameHasOwner',name)
print('Isolated GNOME bus, ownership, heartbeat cache, local veto and release passed')
PY
