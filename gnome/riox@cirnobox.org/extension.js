import Clutter from 'gi://Clutter';
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import Meta from 'gi://Meta';
import Shell from 'gi://Shell';
import St from 'gi://St';

import {Extension} from 'resource:///org/gnome/shell/extensions/extension.js';
import * as Main from 'resource:///org/gnome/shell/ui/main.js';
import * as PanelMenu from 'resource:///org/gnome/shell/ui/panelMenu.js';
import * as PopupMenu from 'resource:///org/gnome/shell/ui/popupMenu.js';

import {activeDesktop, listWindows, parseScope} from './windows.js';

const OWNER = 'org.cirnobox.Riox.Desktop1';
const PATH = '/org/cirnobox/Riox/Gnome1';
const XML = `<node>
<interface name="org.cirnobox.Riox.Gnome1">
  <method name="Privacy"><arg type="u" direction="in"/><arg type="s" direction="in"/><arg type="u" direction="out"/></method>
  <method name="ListNotifications"><arg type="a(ssss)" direction="out"/></method>
  <method name="DismissNotification"><arg type="s" direction="in"/></method>
  <method name="ListWindows">
    <arg type="as" direction="in" name="desktopIds"/>
    <arg type="a(tssss)" direction="out" name="windows"/>
  </method>
</interface>
</node>`;

function busQuery(method, name, signature, cancellable) {
    return new Promise((resolve, reject) => {
        Gio.DBus.session.call('org.freedesktop.DBus', '/org/freedesktop/DBus',
            'org.freedesktop.DBus', method, new GLib.Variant('(s)', [name]),
            new GLib.VariantType(signature), Gio.DBusCallFlags.NO_AUTO_START,
            500, cancellable, (connection, result) => {
                try {
                    resolve(connection.call_finish(result).deepUnpack()[0]);
                } catch (error) {
                    reject(error);
                }
            });
    });
}

export default class RioxExtension extends Extension {
    enable() {
        this._session = new Gio.Cancellable();
        this._timer = 0;
        this._owner = null;
        this._verified = null;
        this._button = new PanelMenu.Button(0, 'Riox', false);
        this._icon = new St.Icon({style_class: 'system-status-icon'});
        this._button.add_child(this._icon);
        this._status = new PopupMenu.PopupMenuItem('', {reactive: false});
        this._button.menu.addMenuItem(this._status);
        this._button.menu.addAction('停止自动共享并禁用扩展', () => {
            this._session.cancel();
            this._setStatus(false);
            Main.extensionManager.disableExtension(this.uuid);
        });
        this._setStatus(false);
        Main.panel.addToStatusArea(this.uuid, this._button);
        this._watch = Gio.bus_watch_name_on_connection(
            Gio.DBus.session, OWNER, Gio.BusNameWatcherFlags.NONE,
            (_bus, _name, owner) => this._changeOwner(owner),
            () => this._changeOwner(null));
        this._exported = Gio.DBusExportedObject.wrapJSObject(XML, this);
        this._exported.export(Gio.DBus.session, PATH);
    }

    _setStatus(active, all = false) {
        // The local publisher can keep its bus name between viewers.
        if (active) {
            this._lastRequest = GLib.get_monotonic_time();
            if (!this._timer) {
                this._timer = GLib.timeout_add_seconds(GLib.PRIORITY_DEFAULT, 1, () => {
                    if (GLib.get_monotonic_time() - this._lastRequest < 5_000_000)
                        return GLib.SOURCE_CONTINUE;
                    this._timer = 0;
                    this._setStatus(false);
                    return GLib.SOURCE_REMOVE;
                });
            }
        } else if (this._timer) {
            GLib.Source.remove(this._timer);
            this._timer = 0;
        }
        const label = active
            ? (all ? 'Riox 共享范围为所有允许的应用' : 'Riox 共享范围为指定应用')
            : 'Riox 自动共享待命';
        if (this._status.label.text === label)
            return;
        this._status.label.text = label;
        this._icon.icon_name = active ? 'media-record-symbolic' : 'video-display-symbolic';
        this._button.accessible_name = label;
    }

    _changeOwner(owner) {
        if (!this._session || this._owner === owner)
            return;
        this._releasePrivacy(false);
        this._veto = false;
        this._owner = owner;
        this._verified = null;
        this._setStatus(false);
    }

    _available(session) {
        return session && session === this._session && !session.is_cancelled() &&
            activeDesktop(Main.sessionMode, GLib.getenv('XDG_SESSION_TYPE') === 'wayland');
    }

    async _authorized(sender, session) {
        if (!sender || !this._available(session))
            return false;
        if (this._owner === sender && this._verified === sender)
            return true;
        // Check the unique sender, not a PID claimed in a request. The
        // asynchronous name watch may still be pending on the first call.
        const owner = await busQuery('GetNameOwner', OWNER, '(s)', session);
        if (owner !== sender)
            return false;
        const pid = await busQuery('GetConnectionUnixProcessID', sender, '(u)', session);
        const path = GLib.file_read_link('/proc/' + pid + '/exe');
        if (GLib.path_get_basename(path) !== 'rioxd')
            return false;
        const current = await busQuery('GetNameOwner', OWNER, '(s)', session);
        if (!this._available(session) || current !== sender)
            return false;
        this._changeOwner(sender);
        this._verified = sender;
        return true;
    }

    async _notifications(invocation, dismiss) {
        const session = this._session;
        const name = 'org.cirnobox.Riox.Notifications1';
        const sender = invocation.get_sender();
        try {
            if (!this._available(session) ||
                await busQuery('GetNameOwner', name, '(s)', session) !== sender)
                throw new Error();
            const pid = await busQuery('GetConnectionUnixProcessID', sender, '(u)', session);
            if (GLib.path_get_basename(GLib.file_read_link('/proc/' + pid + '/exe')) !== 'Riox' ||
                await busQuery('GetNameOwner', name, '(s)', session) !== sender ||
                !this._available(session))
                throw new Error();
            this._notificationsByObject ??= new WeakMap();
            const items = [];
            for (const source of Main.messageTray.getSources()) {
                const app = source.title;
                if (!app || /^riox$/i.test(app))
                    continue;
                for (const note of source.notifications ?? []) {
                    const signature = JSON.stringify([app, note.title, note.body]);
                    let item = this._notificationsByObject.get(note);
                    if (item?.signature !== signature) {
                        item = {signature, key: GLib.uuid_string_random()};
                        this._notificationsByObject.set(note, item);
                    }
                    if (dismiss === item.key) {
                        note.destroy();
                        invocation.return_value(null);
                        return;
                    }
                    if (items.length < 128)
                        items.push([item.key, app, note.title ?? '', note.body ?? '']);
                }
            }
            invocation.return_value(dismiss !== null ? null :
                new GLib.Variant('(a(ssss))', [items]));
        } catch {
            invocation.return_dbus_error('org.freedesktop.DBus.Error.AccessDenied',
                'Riox notifications unavailable');
        }
    }

    ListNotificationsAsync(_args, invocation) {
        return this._notifications(invocation, null);
    }

    DismissNotificationAsync([key], invocation) {
        return this._notifications(invocation, key);
    }

    async ListWindowsAsync([ids], invocation) {
        const session = this._session;
        const deny = () => invocation.return_dbus_error(
            'org.freedesktop.DBus.Error.AccessDenied', 'Riox window sharing unavailable');
        try {
            const scope = parseScope(ids);
            const sender = invocation.get_sender();
            if (!await this._authorized(sender, session) ||
                !this._available(session) || this._verified !== sender)
                return deny();

            const apps = Shell.AppSystem.get_default().get_running();
            const rows = listWindows(apps, scope, Meta.WindowType.NORMAL);
            this._setStatus(true, scope.all);
            invocation.return_value(new GLib.Variant('(a(tssss))', [rows]));
        } catch {
            // Never expose window details in policy errors or journal output.
            deny();
        }
    }

    async PrivacyAsync([command, label], invocation) {
        const session = this._session;
        try {
            if (command > 2 || label.length > 160 ||
                !await this._authorized(invocation.get_sender(), session) ||
                !this._available(session) || this._owner !== invocation.get_sender())
                throw new Error();
            if (command === 1)
                this._releasePrivacy(false);
            if (command === 2 && !this._shield && !this._veto) {
                try {
                    this._showPrivacy(label);
                } catch {
                    this._releasePrivacy(true);
                }
            }
            this._heartbeat = GLib.get_monotonic_time();
            invocation.return_value(new GLib.Variant('(u)', [
                this._veto ? 3 : this._shield ? 2 : 1,
            ]));
        } catch {
            invocation.return_dbus_error('org.cirnobox.Riox.Unavailable', 'Unavailable');
        }
    }

    _releasePrivacy(veto) {
        if (veto)
            this._veto = true;
        const shield = this._shield;
        this._shield = null;
        if (!shield)
            return;
        if (shield.timer)
            GLib.Source.remove(shield.timer);
        try {
            if (shield.grab)
                Main.popModal(shield.grab);
        } finally {
            shield.actor.destroy();
        }
    }

    _showPrivacy(label) {
        if (Main.modalCount || Main.overview.visible || !Main.layoutManager.monitors.length)
            throw new Error();
        const actor = new St.Widget({reactive: true, can_focus: true,
            style: 'background-color: black;'});
        const shield = {actor, labels: [], presses: [], held: false};
        this._shield = shield;
        const layout = () => Main.layoutManager.monitors
            .map(m => [m.x, m.y, m.width, m.height].join(',')).join('|');
        const initial = layout();
        actor.set_size(global.stage.width, global.stage.height);
        for (const m of Main.layoutManager.monitors) {
            const text = new St.Label({style: 'color: white; font-size: 19px;'});
            actor.add_child(text);
            shield.labels.push({text, m});
        }
        const paint = now => {
            for (const {text, m} of shield.labels) {
                text.text = now < shield.hintUntil
                    ? '本机输入已暂停    连按三次 Esc 退出隐私屏' : label;
                const dx = Math.min(36, m.width * 0.05) * Math.sin(now / 18000000);
                const dy = Math.min(26, m.height * 0.05) * Math.cos(now / 24000000);
                text.set_position(Math.round(m.x + (m.width - text.width) / 2 + dx),
                    Math.round(m.y + (m.height - text.height) / 2 + dy));
            }
        };
        shield.hintUntil = GLib.get_monotonic_time() + 3000000;
        actor.connect('event', (_actor, event) => {
            const type = event.type();
            const now = GLib.get_monotonic_time();
            if (type === Clutter.EventType.KEY_RELEASE) {
                if (event.get_key_symbol() === Clutter.KEY_Escape)
                    shield.held = false;
            } else if ([Clutter.EventType.KEY_PRESS, Clutter.EventType.MOTION,
                Clutter.EventType.BUTTON_PRESS, Clutter.EventType.SCROLL,
                Clutter.EventType.TOUCH_BEGIN].includes(type)) {
                shield.hintUntil = now + 3000000;
                if (type === Clutter.EventType.KEY_PRESS &&
                    event.get_key_symbol() === Clutter.KEY_Escape && !shield.held) {
                    shield.held = true;
                    shield.presses = shield.presses.filter(t => now - t <= 1500000);
                    shield.presses.push(now);
                    if (shield.presses.length === 3)
                        this._releasePrivacy(true);
                } else if (type === Clutter.EventType.KEY_PRESS &&
                    event.get_key_symbol() !== Clutter.KEY_Escape) {
                    shield.presses = [];
                }
            }
            return Clutter.EVENT_STOP;
        });
        Main.uiGroup.add_child(actor);
        shield.grab = Main.pushModal(actor, {actionMode: Shell.ActionMode.SYSTEM_MODAL});
        // Mutter 18 removed GrabState. Require an unrevoked grab held by
        // our own actor on newer Shell versions, never assume success.
        const ownsSeat = () => {
            if (typeof shield.grab?.get_seat_state === 'function' && Clutter.GrabState)
                return shield.grab.get_seat_state() === Clutter.GrabState.ALL;
            return shield.grab?.is_revoked?.() === false &&
                global.stage.get_grab_actor?.() === actor;
        };
        if (!ownsSeat())
            throw new Error();
        actor.grab_key_focus();
        if (global.stage.get_key_focus() !== actor)
            throw new Error();
        paint(GLib.get_monotonic_time());
        shield.timer = GLib.timeout_add(GLib.PRIORITY_DEFAULT, 150, () => {
            try {
                const now = GLib.get_monotonic_time();
                if (!this._available(this._session) || now - this._heartbeat > 3000000 ||
                    global.stage.get_key_focus() !== actor || layout() !== initial ||
                    !actor.mapped || !ownsSeat())
                    throw new Error();
                paint(now);
                return GLib.SOURCE_CONTINUE;
            } catch {
                shield.timer = 0;
                this._releasePrivacy(true);
                return GLib.SOURCE_REMOVE;
            }
        });
    }

    disable() {
        this._releasePrivacy(false);
        this._setStatus(false);
        this._session.cancel();
        this._session = null;
        Gio.bus_unwatch_name(this._watch);
        this._watch = 0;
        this._exported.unexport();
        this._exported = null;
        this._owner = null;
        this._verified = null;
        this._button.destroy();
        this._button = null;
        this._status = null;
        this._icon = null;
    }
}
