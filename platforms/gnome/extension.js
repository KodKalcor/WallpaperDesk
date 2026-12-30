// MIT, KodKalcor. All playback, decoding, timers and media paths stay in C.
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import Meta from 'gi://Meta';
import {Extension} from 'resource:///org/gnome/shell/extensions/extension.js';
import * as Main from 'resource:///org/gnome/shell/ui/main.js';

const service = 'io.github.kodkalcor.WallpaperDesk.Gnome';
const path = '/io/github/kodkalcor/WallpaperDesk/Gnome';
const appId = 'io.github.kodkalcor.WallpaperDesk.Wallpaper';
const xml = `<node>
    <interface name="io.github.kodkalcor.WallpaperDesk.Gnome1">
        <method name="Begin">
            <arg type="s" direction="in" name="output"/>
            <arg type="s" direction="out" name="token"/>
            <arg type="u" direction="out" name="state"/>
        </method>
        <method name="Confirm">
            <arg type="s" direction="in" name="title"/>
            <arg type="b" direction="out" name="desktop"/>
        </method>
        <method name="Opacity">
            <arg type="s" direction="in" name="title"/>
            <arg type="u" direction="in" name="alpha"/>
            <arg type="b" direction="out" name="accepted"/>
        </method>
        <signal name="Visibility"><arg type="u" name="state"/></signal>
    </interface>
</node>`;

function monitor(name) {
    const index = global.backend.get_monitor_manager().get_monitor_for_connector(name);
    return Main.layoutManager.monitors[index];
}

function place(win, name) {
    const screen = monitor(name);
    if (screen)
        win.move_resize_frame(false, screen.x, screen.y, screen.width, screen.height);
}

// Locked sessions keep existing players paused and reject new registrations.
function visibility(output) {
    if (Main.sessionMode.isLocked || Main.sessionMode.currentMode === 'unlock-dialog')
        return 2;
    const screens = output === '*' ? Main.layoutManager.monitors : [monitor(output)];
    return screens.some(screen => screen && !screen.inFullscreen) ? 0 : 1;
}

export default class WallpaperDesk extends Extension {
    enable() {
        this._sessions = new Map();
        this._windows = new Map();
        this._cancellable = new Gio.Cancellable();
        this._created = global.display.connect('window-created', (_display, win) => this._inspect(win));
        this._layout = Main.layoutManager.connect('monitors-changed', () => {
            for (const [win, record] of this._windows) {
                if (record.shown)
                    place(win, record.name);
            }
            this._refresh();
        });
        this._fullscreen = global.display.connect('in-fullscreen-changed', () => this._refresh());
        this._mode = Main.sessionMode.connect('updated', () => this._refresh());
        this._api = Gio.DBusExportedObject.wrapJSObject(xml, this);
        this._api.export(Gio.DBus.session, path);
        this._owner = Gio.bus_own_name_on_connection(Gio.DBus.session, service,
            Gio.BusNameOwnerFlags.DO_NOT_QUEUE, null, null);
    }

    _refresh() {
        for (const [sender, session] of this._sessions) {
            const state = visibility(session.output);
            if (session.state !== state) {
                session.state = state;
                Gio.DBus.session.emit_signal(sender, path, service + '1', 'Visibility', new GLib.Variant('(u)', [state]));
            }
        }
    }

    ConfirmAsync([title], invocation) {
        const sender = invocation.get_sender();
        const matches = [...this._windows.values()].some(record =>
            record.sender === sender && record.title === title && record.desktop);
        invocation.return_value(new GLib.Variant('(b)', [matches]));
    }

    OpacityAsync([title, alpha], invocation) {
        const sender = invocation.get_sender();
        let accepted = false;
        if (alpha <= 255 && this._sessions.has(sender)) {
            for (const [win, record] of this._windows) {
                if (!record.desktop || record.sender !== sender || record.title !== title)
                    continue;
                record.alpha = alpha;
                if (record.shown)
                    win.get_compositor_private()?.set_opacity(alpha);
                accepted = true;
                break;
            }
        }
        invocation.return_value(new GLib.Variant('(b)', [accepted]));
    }

    BeginAsync([output], invocation) {
        const sender = invocation.get_sender();
        const fail = () => invocation.return_dbus_error('io.github.kodkalcor.WallpaperDesk.Gnome.Unavailable',
            'Unable to register this Wayland player or output');
        if (this._sessions.size >= 16 || this._sessions.has(sender) ||
            !output || output.length > 128 || (output !== '*' && !monitor(output))) {
            fail();
            return;
        }

        // A title or app ID alone must never reclassify another application.
        // Match the bus daemon's peer PID to the compositor's Wayland client.
        const guard = this._cancellable;
        const bus = invocation.get_connection();
        bus.call('org.freedesktop.DBus', '/org/freedesktop/DBus', 'org.freedesktop.DBus',
            'GetConnectionUnixProcessID', new GLib.Variant('(s)', [sender]),
            new GLib.VariantType('(u)'), Gio.DBusCallFlags.NONE, 1000, guard, (conn, res) => {
                try {
                    const [pid] = conn.call_finish(res).deepUnpack();
                    if (guard.is_cancelled() || !pid || this._sessions.has(sender) || this._sessions.size >= 16) {
                        fail();
                        return;
                    }
                    const state = visibility(output);
                    if (state === 2) {
                        fail();
                        return;
                    }
                    const token = GLib.uuid_string_random();
                    const watch = Gio.bus_watch_name_on_connection(bus, sender, Gio.BusNameWatcherFlags.NONE,
                        null, () => this._end(sender));
                    this._sessions.set(sender, {pid, token, watch, output, state});
                    invocation.return_value(new GLib.Variant('(su)', [token, state]));
                } catch {
                    fail();
                }
            });
    }

    _inspect(win) {
        if (!this._sessions.size || win.get_client_type() !== Meta.WindowClientType.WAYLAND)
            return;
        const pid = win.get_pid();
        if (![...this._sessions.values()].some(session => session.pid === pid))
            return;
        const record = {pid, signals: [], name: null};
        this._windows.set(win, record);
        const classify = () => {
            if (record.name || win.get_wm_class() !== appId)
                return;
            const title = win.get_title() ?? '';
            for (const [sender, session] of this._sessions) {
                const prefix = 'WallpaperDesk ' + session.token + ' ';
                if (pid !== session.pid || !title.startsWith(prefix))
                    continue;
                const client = /^([0-9]{1,10}) (.{1,128})$/.exec(title.slice(prefix.length));
                const name = client?.[2];
                if (!name || (session.output !== '*' && session.output !== name) || !monitor(name))
                    return;
                record.title = title;
                record.name = name;
                record.sender = sender;
                win.set_type(Meta.WindowType.DESKTOP);
                win.hide_from_window_list();
                win.stick();
                record.desktop = win.get_window_type() === Meta.WindowType.DESKTOP;
                record.signals.push(win.connect('shown', () => {
                    record.shown = true;
                    if (record.alpha !== undefined)
                        win.get_compositor_private()?.set_opacity(record.alpha);
                    place(win, name);
                    win.lower();
                }));
                return;
            }
        };
        record.signals.push(win.connect('unmanaged', () => this._forget(win)));
        record.signals.push(win.connect('notify::title', classify));
        record.signals.push(win.connect('notify::wm-class', classify));
        classify();
    }

    _forget(win) {
        const record = this._windows.get(win);
        if (!record)
            return;
        this._windows.delete(win);
        for (const signal of record.signals)
            win.disconnect(signal);
    }

    _end(sender) {
        const session = this._sessions.get(sender);
        if (!session)
            return;
        this._sessions.delete(sender);
        Gio.bus_unwatch_name(session.watch);
        for (const [win, record] of this._windows) {
            if (record.sender === sender || (!record.sender && session.pid === record.pid))
                this._forget(win);
        }
    }

    disable() {
        this._cancellable.cancel();
        this._api.unexport();
        Gio.bus_unown_name(this._owner);
        global.display.disconnect(this._created);
        global.display.disconnect(this._fullscreen);
        Main.sessionMode.disconnect(this._mode);
        Main.layoutManager.disconnect(this._layout);
        for (const sender of this._sessions.keys())
            this._end(sender);
        for (const win of this._windows.keys())
            this._forget(win);
        this._sessions = this._windows = this._api = this._cancellable = null;
    }
}
