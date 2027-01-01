// KWin 6. Only match a specific desktop/application ID. Never transmit a list
// of windows, paths, titles, coordinates, PIDs or screen contents.
(function () {
    "use strict";
    const service = "org.cirnobox.Riox.KWinIdentity1";
    const path = "/org/cirnobox/Riox/KWinIdentity1";
    const bus = "org.freedesktop.DBus";
    const busPath = "/org/freedesktop/DBus";

    function appId(input) {
        if (!input) return "";
        let value = String(input);
        if (value.endsWith(".desktop")) {
            value = value.slice(0, -8);
            if (value[0] === "/") value = value.split("/").pop();
        }
        if (value.indexOf("..") !== -1) return "";
        return /^[A-Za-z0-9_][A-Za-z0-9_.+@-]{0,254}$/.test(value) ? value : "";
    }
    function internal(id) {
        return /^(?:org\.cirnobox\.(?:riox(?:\.remote\..+)?|srvxd?)|riox(?:d|-clipboard|-icons)?|srvx(?:d|ctl)?)$/i.test(id);
    }
    function resolve(candidate) {
        if (!candidate || candidate !== appId(candidate)) return "";
        const key = candidate.toLowerCase();
        let result = "";
        let ambiguous = false;
        const windows = workspace.windowList();
        for (let i = 0; i < windows.length; ++i) {
            const w = windows[i];
            if (!w || w.deleted || (!w.normalWindow && !w.dialog)) continue;
            const desktop = appId(w.desktopFileName);
            const resource = appId(w.resourceClass);
            if (desktop.toLowerCase() !== key && resource.toLowerCase() !== key) continue;
            // An empty reply means "use the original hint" in the portal.
            // Return an excluded ID even when only the other alias identifies Riox.
            if (internal(desktop) || internal(resource)) return "org.cirnobox.Riox";
            if (!desktop) continue;
            if (candidate === desktop) return desktop;
            if (result && result !== desktop) ambiguous = true;
            result = desktop;
        }
        return ambiguous ? "" : result;
    }

    // Only a desktop component which already knows the compositor UUID
    // and the app ID can ask us to validate an automatic capture target.
    function confirm(request) {
        const fields = request.slice(1).split("|");
        if (fields.length !== 2 || !/^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$/i.test(fields[0])
            || !fields[1] || fields[1] !== appId(fields[1])) return "";
        const windows = workspace.windowList();
        for (let i = 0; i < windows.length; ++i) {
            const w = windows[i];
            if (!w || w.deleted || String(w.internalId).replace(/[{}]/g, "").toLowerCase() !== fields[0].toLowerCase()) continue;
            if ((!w.normalWindow && !w.dialog) || w.skipTaskbar || w.minimized ||
                w.hidden || w.specialWindow || w.lockScreen || w.excludeFromCapture ||
                w.inputMethod || w.internal || internal(fields[1]) || internal(appId(w.resourceClass)) ||
                appId(w.desktopFileName) !== fields[1]) return "";
            return appId(w.resourceClass) || fields[1];
        }
        return "";
    }
    // Scripts can initiate asynchronous D-Bus calls but cannot export
    // methods. Leave one call pending while the portal chooser is open.
    let outstanding = false;
    let generation = 0;
    const watchdog = new QTimer();
    watchdog.singleShot = true;
    function arm(ms) {
        watchdog.interval = ms;
        watchdog.start();
    }
    function idle() {
        outstanding = false;
        arm(6000);
    }
    function next(owner, previous, answer) {
        const epoch = ++generation;
        arm(15000);
        callDBus(owner, path, service, "Next", previous, answer, function (candidate) {
            if (epoch !== generation) return;
            if (!candidate) {
                idle();
                return;
            }
            if (candidate[0] === "!" && candidate.length <= 293) {
                next(owner, candidate, confirm(candidate));
                return;
            }
            const id = appId(candidate);
            if (!id || id !== candidate) {
                idle();
                return;
            }
            next(owner, id, resolve(id));
        });
    }
    function lookForSession() {
        if (outstanding) return;
        outstanding = true;
        const epoch = ++generation;
        arm(3000);
        callDBus(bus, busPath, bus, "NameHasOwner", service, function (present) {
            if (epoch !== generation) return;
            if (!present) {
                idle();
                return;
            }
            callDBus(bus, busPath, bus, "GetNameOwner", service, function (owner) {
                if (epoch !== generation) return;
                if (owner && owner[0] === ":") next(owner, "", "");
                else idle();
            });
        });
    }
    // KWin suppresses callbacks for vanished services. Re-arm on timeout
    // without accepting a callback from the old session.
    watchdog.timeout.connect(function () {
        outstanding = false;
        lookForSession();
    });
    // Opening the picker wakes the bridge. Coalesce bursts of window events.
    const events = new QTimer();
    events.interval = 120;
    events.singleShot = true;
    events.timeout.connect(lookForSession);
    function wake() {
        if (!outstanding && !events.active) events.start();
    }
    workspace.windowAdded.connect(wake);
    workspace.windowActivated.connect(wake);
    lookForSession();
}());
