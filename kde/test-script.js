"use strict";
const assert = require("node:assert/strict");
const fs = require("node:fs");
const path = require("node:path");
const vm = require("node:vm");
const root = path.join(__dirname, "riox-window-identity");
const metadata = JSON.parse(fs.readFileSync(path.join(root, "metadata.json")));
assert.equal(metadata.KPlugin.EnabledByDefault, false);
assert.equal(metadata.KPackageStructure, "KWin/Script");
const source = fs.readFileSync(path.join(root, "contents", metadata["X-Plasma-MainScript"]), "utf8");
let owner = "";
let trigger, next, answer;
const timers = [];
let reads = 0;
let windows = [];
const onWindow = {connect(fn) {trigger = fn;}};
const context = {
  workspace: {
    windowAdded: onWindow, windowActivated: onWindow,
    windowList() { ++reads; return windows; }
  },
  QTimer: class {
    constructor() {
      timers.push(this);
      this.timeout = {connect: fn => {this.tick = fn;}};
    }
    start() {this.active = true;}
    fire() {assert.ok(this.active);this.active = false;this.tick();}
  },
  callDBus(to, object, iface, method, ...args) {
    if (to === "org.freedesktop.DBus") {
      assert.equal(object, "/org/freedesktop/DBus");
      assert.equal(iface, to);
      assert.equal(args[0], "org.cirnobox.Riox.KWinIdentity1");
      assert.ok(["NameHasOwner", "GetNameOwner"].includes(method));
      args[1](method === "NameHasOwner" ? !!owner : owner);
      return;
    }
    assert.equal(to, owner);
    assert.equal(object, "/org/cirnobox/Riox/KWinIdentity1");
    assert.equal(iface, "org.cirnobox.Riox.KWinIdentity1");
    assert.equal(method, "Next");
    assert.equal(args.length, 3);
    answer = args.slice(0,2);
    next = args[2];
  },
};
vm.runInNewContext(source, context);
const [watchdog, events] = timers;
assert.equal(watchdog.interval, 6000);
watchdog.fire();
trigger();
events.fire();
assert.equal(reads, 0);
assert.equal(next, undefined);
owner = ":1.24";
trigger();
events.fire();
assert.deepEqual(answer, ["", ""]);
assert.equal(reads, 0);
function check(id, expected) {
  next(id);
  assert.deepEqual(answer, [id, expected]);
}
function app(name) {
  return {normalWindow:true, desktopFileName:name, resourceClass:"editor",
          get caption() {throw Error("cannot use titles");},
          get pid() {throw Error("cannot use process ids");}};
}
windows = [app("/opt/org.kde.kate.desktop"), app("org.kde.kate")];
check("org.kde.kate","org.kde.kate");
check("editor","org.kde.kate");
check("other","");
for (const invalid of ["../editor", "/opt/org.kde.kate.desktop", "a..b", "??"]) {
  const before = reads;
  next(invalid);
  assert.equal(reads, before);
  trigger();
  events.fire();
}
windows.push(app("org.example.Editor"));
check("editor","");
check("org.kde.kate","org.kde.kate");
windows = [{deleted:true, normalWindow:true, desktopFileName:"editor"},
           {normalWindow:false, desktopFileName:"editor"}];
check("editor","");
const stale = next;
owner = ":1.25";
watchdog.fire();
stale("editor");
assert.deepEqual(answer, ["",""]);
windows = [app("org.example.Editor")];
check("editor", "org.example.Editor");
const uuid = "40454fa5-504d-4ade-b041-ec85d51d657c";
const current = app("org.kde.kate");
current.internalId = "{" + uuid + "}";
windows = [current];
const query = "!" + uuid + "|org.kde.kate";
check(query,"editor");
current.resourceClass = "org.cirnobox.Riox.Remote.s123.a456";
check("org.kde.kate","org.cirnobox.Riox");
check(query,"");
current.resourceClass = "editor";
current.desktopFileName = "org.cirnobox.Riox.Remote.s123.a456.desktop";
check("!" + uuid + "|org.cirnobox.Riox.Remote.s123.a456","");
current.desktopFileName = "org.kde.kate";
check("!" + uuid + "|org.kde.konsole","");
check("!" + uuid.replace("4045", "4046") + "|org.kde.kate","");
check("!bogus|org.kde.kate","");
for (const flag of ["deleted", "hidden", "inputMethod", "internal", "minimized",
                    "specialWindow", "skipTaskbar", "lockScreen", "excludeFromCapture"]) {
  current[flag] = true;
  check(query,"");
  current[flag] = false;
}
current.normalWindow = false;
check(query,"");
current.dialog = true;
check(query,"editor");
console.log("KWin identity: privacy, aliases, restart, exact UUID and capture exclusions OK");
