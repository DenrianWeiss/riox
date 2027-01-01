import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {runInNewContext} from 'node:vm';

const read = file => readFileSync(new URL('riox@cirnobox.org/' + file, import.meta.url), 'utf8');
const metadata = JSON.parse(read('metadata.json'));
assert.equal(metadata.uuid, 'riox@cirnobox.org');
assert.deepEqual(metadata['session-modes'], ['user']);
assert.deepEqual(metadata['shell-version'], ['45', '46', '47', '48', '49', '50']);
const {activeDesktop, listWindows, parseScope} = await import(
    'data:text/javascript;base64,' + Buffer.from(read('windows.js')).toString('base64'));

for (const invalid of [[], ['*', 'org.example.App'], [''], ['../foo'], ['bad\nname'],
    ['~private'], [4], Array(513).fill('x')])
    assert.throws(() => parseScope(invalid));
const scope = parseScope(['org.example.Editor.desktop']);
assert.ok(!scope.all && scope.allowed.has('org.example.Editor'));
const all = parseScope(['*']);
const win = (id, extra = {}) => ({
    get_id: () => id,
    is_override_redirect: () => false,
    get_window_type: () => 0,
    get_title: () => '编辑器',
    get_wm_class: () => 'Editor',
    is_hidden: () => false,
    ...extra,
});
const app = (id, windows, icon = 'editor') => ({
    get_id: () => id,
    get_windows: () => windows,
    get_app_info: () => ({get_icon: () => ({get_names: () => [icon]})}),
});
const apps = [
    app('org.example.Editor.desktop', [win(4294967304), win(42), win(42),
        win(1, {minimized: true}), win(2, {skip_taskbar: true}),
        win(3, {is_override_redirect: () => true}), win(4, {get_window_type: () => 1}),
        win(5, {is_hidden: () => true}), win(0), win(Number.MAX_SAFE_INTEGER + 1)]),
    app('org.example.Draw', [win(6)], '/home/user/.private/icon'),
    app('org.gnome.Shell.desktop', [win(7)]),
    app('riox.desktop', [win(8)]),
    app('org.cirnobox.Riox.Remote.s123.a456.desktop', [win(10)]),
    app('org.example.Wrapper', [win(11, {get_wm_class: () => 'ORG.CIRNOBOX.RIOX.REMOTE.s1.a2'})]),
    app('org.example.Proxy', [win(9, {get_wm_class: () => 'org.cirnobox.Riox.Remote.x'})]),
];
const selected = listWindows(apps, scope, 0);
assert.deepEqual(selected, [4294967304, 42].map(id => [id,
    'org.example.Editor.desktop', '编辑器', 'Editor', 'editor']));
assert.deepEqual(listWindows(apps, all, 0), [...selected,
    [6, 'org.example.Draw.desktop', '编辑器', 'Editor', '']]);
assert.equal(listWindows([app('Many', Array.from({length: 100}, (_, i) => win(i + 1)))],
    all, 0).length, 64);

let owner = ':1.47', executable = 'rioxd', exported = false;
let watcher, stop, reads = 0;
const sessionMode = {currentMode: 'user', isLocked: false, isGreeter: false};
const ubuntu = {currentMode: 'ubuntu', parentMode: 'user', isPrimary: true};
assert.ok(activeDesktop(ubuntu, true));
assert.ok(!activeDesktop(ubuntu, false));
assert.ok(!activeDesktop({...ubuntu, currentMode: 'unlock-dialog'}, true));
assert.ok(!activeDesktop({...ubuntu, isGreeter: true}, true));
assert.ok(!activeDesktop({...ubuntu, isPrimary: false}, true));
let tick, clock = 0;
const service = {
    call(_to, _path, _iface, method, _args, _type, _flags, _timeout, _cancel, cb) {
        const value = method === 'GetNameOwner' ? owner : 123;
        queueMicrotask(() => cb(this, value));
    },
    call_finish: value => ({deepUnpack: () => [value]}),
};
const context = {
    activeDesktop, listWindows, parseScope,
    Main: {sessionMode, panel: {addToStatusArea() {}},
        extensionManager: {disableExtension: id => assert.equal(id, metadata.uuid)}},
    Meta: {WindowType: {NORMAL: 0}},
    Shell: {AppSystem: {get_default: () => ({get_running() { reads++; return apps; }})}},
    St: {Icon: class {}},
    PanelMenu: {Button: class {
        menu = {addMenuItem() {}, addAction(_label, callback) { stop = callback; }};
        add_child() {}
        destroy() {}
    }},
    PopupMenu: {PopupMenuItem: class {label = {};}},
    Gio: {
        DBus: {session: service},
        Cancellable: class {
            cancel() { this.cancelled = true; }
            is_cancelled() { return this.cancelled; }
        },
        BusNameWatcherFlags: {NONE: 0},
        DBusCallFlags: {NO_AUTO_START: 1},
        bus_watch_name_on_connection(_bus, name, _flags, cb) {
            assert.equal(name, 'org.cirnobox.Riox.Desktop1');
            watcher = cb;
            return 9;
        },
        bus_unwatch_name(id) { assert.equal(id, 9); },
        DBusExportedObject: {wrapJSObject(xml) {
            assert.match(xml, /a\(tssss\)/);
            return {
                export(_connection, path) {
                    assert.equal(path, '/org/cirnobox/Riox/Gnome1');
                    exported = true;
                },
                unexport() { exported = false; },
            };
        }},
    },
    GLib: {
        getenv: () => 'wayland',
        SOURCE_CONTINUE: true,
        SOURCE_REMOVE: false,
        get_monotonic_time: () => clock,
        timeout_add_seconds(_priority, _seconds, callback) {
            tick = callback;
            return 7;
        },
        Source: {remove: id => assert.equal(id, 7)},
        file_read_link: () => '/usr/bin/' + executable,
        path_get_basename: path => path.split('/').pop(),
        VariantType: class {},
        Variant: class {
            constructor(type, value) {this.type = type; this.value = value;}
        },
    },
    Extension: class {uuid = metadata.uuid;},
};
const source = read('extension.js').replace(/^import .*;$/gm, '')
    .replace('export default class', 'class');
const extension = runInNewContext(source + '\nnew RioxExtension()', context);
extension.enable();
assert.equal(exported, true);
let serial = 0, removed = false;
context.GLib.uuid_string_random = () => String(++serial);
const alert = {title: '测试', body: '一', destroy() { removed = true; }};
context.Main.messageTray = {getSources: () => [
    {title: 'Calendar', notifications: [alert]},
    {title: 'Riox', notifications: [{title: '镜像', body: '二'}]},
]};
async function notifications(key = null) {
    let result;
    await extension._notifications({
        get_sender: () => owner,
        return_dbus_error: () => {result = false;},
        return_value: value => {result = value?.value[0] ?? true;},
    }, key);
    return result;
}
assert.equal(await notifications(), false);
executable = 'Riox';
const list = await notifications();
assert.equal(list.length, 1);
assert.equal(list[0][1], 'Calendar');
alert.body = '更新';
await notifications(list[0][0]);
assert.ok(!removed);
sessionMode.isLocked = true;
assert.equal(await notifications(), false);
sessionMode.isLocked = false;
await notifications((await notifications())[0][0]);
assert.ok(removed);
executable = 'rioxd';
async function query(sender = owner, ids = ['org.example.Editor']) {
    let result;
    await extension.ListWindowsAsync([ids], {
        get_sender: () => sender,
        return_dbus_error: () => {result = false;},
        return_value(variant) {
            assert.equal(variant.type, '(a(tssss))');
            result = variant.value[0];
        },
    });
    return result;
}
assert.equal(await query(':1.9'), false);
assert.equal(await query(owner, []), false);
executable = 'unknown';
assert.equal(await query(), false);
assert.equal(reads, 0);
executable = 'rioxd';
assert.deepEqual(await query(), selected);
assert.equal(tick(), true);
clock += 5_000_000;
assert.equal(tick(), false);
assert.equal(extension._status.label.text, 'Riox 自动共享待命');
sessionMode.isLocked = true;
assert.equal(await query(), false);
sessionMode.isLocked = false;
sessionMode.currentMode = 'unlock-dialog';
assert.equal(await query(), false);
sessionMode.currentMode = 'user';
owner = ':1.48';
watcher(service, null, owner);
assert.equal(await query(':1.47'), false);
assert.equal(reads, 1);
const pending = query();
extension.disable();
assert.equal(await pending, false);
assert.equal(exported, false);
extension.enable();
assert.deepEqual(await query(), selected);
stop();
assert.equal(await query(), false);
extension.disable();
assert.equal(reads, 2);
console.log('GNOME identity, scope, exclusions, D-Bus ownership, lock and disable checks passed');

// Exercise the actual extension methods with a fake Shell seat. Never grab the
// developer's physical keyboard while testing watchdog and failure paths.
let focus, timer, pops = 0, seat = 3;
context.Clutter = {GrabState: {ALL: 3}, EventType: {
    KEY_PRESS: 1, KEY_RELEASE: 2, MOTION: 3}, KEY_Escape: 27, EVENT_STOP: true};
context.Shell.ActionMode = {SYSTEM_MODAL: 1};
context.global = {stage: {width: 1600, height: 900, get_key_focus: () => focus}};
context.St.Widget = class {
    mapped = true;
    set_size() {}
    add_child() {}
    grab_key_focus() { focus = this; }
    connect(_, cb) { this.event = cb; }
    destroy() { this.mapped = false; }
};
context.St.Label = class { width = 220; height = 36; set_position() {} };
Object.assign(context.Main, {
    overview: {visible: false}, uiGroup: {add_child() {}},
    layoutManager: {monitors: [{x: 0, y: 0, width: 800, height: 900},
        {x: 800, y: 0, width: 800, height: 900}]},
    pushModal: () => ({get_seat_state: () => seat}),
    popModal: () => pops++,
});
context.GLib.timeout_add = (_priority, ms, cb) => { timer = cb; return 7; };
extension.enable();
const privacy = async (cmd, sender = owner) => {
    let result;
    await extension.PrivacyAsync([cmd, '测试'], {
        get_sender: () => sender,
        return_dbus_error: () => { result = false; },
        return_value: v => { result = v.value[0]; },
    });
    return result;
};
assert.equal(await privacy(2, ':1.8'), false);
assert.equal(await privacy(0), 1);
assert.equal(await privacy(2), 2);
assert.equal(extension._shield.labels.length, 2);
const key = (type, symbol = 27) => focus.event(null, {type: () => type, get_key_symbol: () => symbol});
clock += 3100000;
assert.equal(await privacy(0), 2);
assert.ok(timer());
assert.equal(extension._shield.labels[0].text.text, '测试');
key(3);
timer();
assert.match(extension._shield.labels[1].text.text, /Esc/);
key(1); key(1); key(1);
assert.ok(focus.mapped);
key(2); key(1); key(2); key(1);
assert.equal(pops, 1);
assert.equal(await privacy(2), 3);
assert.equal(await privacy(1), 3);
const reconnect = () => {owner += '1'; watcher(service, null, owner);};
reconnect();
assert.equal(await privacy(2), 2);
clock += 3100000;
assert.equal(timer(), false);
assert.ok(!focus.mapped);
reconnect();
seat = 1;
assert.equal(await privacy(2), 3);
assert.ok(!focus.mapped);
seat = 3;
reconnect();
assert.equal(await privacy(2), 2);
sessionMode.isLocked = true;
assert.equal(timer(), false);
assert.ok(!focus.mapped);
sessionMode.isLocked = false;
reconnect();
assert.equal(await privacy(2), 2);
context.Main.layoutManager.monitors.pop();
assert.equal(timer(), false);
let revoked = false, holder;
delete context.Clutter.GrabState;
context.Main.pushModal = actor => {
    holder = actor;
    return {is_revoked: () => revoked};
};
context.global.stage.get_grab_actor = () => holder;
reconnect();
assert.equal(await privacy(2), 2);
revoked = true;
assert.equal(timer(), false);
assert.ok(!focus.mapped);
revoked = false;
reconnect();
assert.equal(await privacy(2), 2);
holder = null;
assert.equal(timer(), false);
assert.ok(!focus.mapped);
reconnect();
assert.equal(await privacy(2), 2);
assert.equal(await privacy(1), 1);
assert.ok(!focus.mapped);
assert.equal(await privacy(2), 2);
extension.disable();
assert.ok(!focus.mapped);
console.log('GNOME privacy ownership, seat, exit, hints, watchdog and topology checks passed');
