// Process only the app IDs in the user's local grant. Never use a window
// title, command line, or WM_CLASS to decide whether an app is allowed.
const blocked = /^(?:org\.cirnobox\.(?:riox(?:\.remote\..+)?|srvxd?)|riox(?:d|-clipboard|-icons)?|srvx(?:d|ctl)?|org\.gnome\.(?:shell(?:\..*)?|ScreenSaver|keyring|PolicyKit.*))$/i;

function normalize(id) {
    if (typeof id !== 'string' || id.length > 255 ||
        !/^[A-Za-z0-9_][A-Za-z0-9_.+@-]*$/.test(id) || id.includes('..'))
        return '';
    return id.endsWith('.desktop') ? id.slice(0, -8) : id;
}

export function parseScope(ids) {
    if (!Array.isArray(ids) || !ids.length || ids.length > 512)
        throw new Error('Missing or excessive application scope');
    if (ids.length === 1 && ids[0] === '*')
        return {all: true, allowed: new Set()};
    const allowed = new Set(ids.map(normalize));
    if (allowed.has(''))
        throw new Error('Invalid desktop ID');
    return {all: false, allowed};
}

export function activeDesktop(mode, wayland) {
    if (!wayland || !mode || mode.isLocked || mode.isGreeter ||
        mode.currentMode === 'unlock-dialog' || mode.currentMode === 'gdm')
        return false;
    return mode.currentMode === 'user' ||
        (mode.isPrimary === true && mode.parentMode === 'user');
}

function iconName(app) {
    // A file path could expose a private home directory. Only return a
    // plain theme key. The receiver never needs to open a source-side path.
    const choices = app.get_app_info()?.get_icon()?.get_names?.() ?? [];
    return choices.find(key => normalize(key)) ?? '';
}

export function listWindows(apps, scope, normalType) {
    const rows = [];
    const seen = new Set();
    for (const app of apps) {
        const id = normalize(app.get_id());
        if (!id || blocked.test(id) || (!scope.all && !scope.allowed.has(id)))
            continue;
        const icon = iconName(app);
        for (const window of app.get_windows()) {
            if (window.is_override_redirect() ||
                window.get_window_type() !== normalType ||
                window.skip_taskbar || window.minimized || window.is_hidden())
                continue;
            const wmClass = window.get_wm_class() ?? '';
            if (blocked.test(wmClass) || blocked.test(normalize(wmClass)))
                continue;
            const token = Number(window.get_id());
            if (!Number.isSafeInteger(token) || token < 1 || seen.has(token))
                continue;
            seen.add(token);
            const title = window.get_title() ?? '';
            if (wmClass.length > 255 || title.length > 4096)
                continue;
            rows.push([token, id + '.desktop', title, wmClass, icon]);
            if (rows.length === 64)
                return rows;
        }
    }
    return rows;
}
