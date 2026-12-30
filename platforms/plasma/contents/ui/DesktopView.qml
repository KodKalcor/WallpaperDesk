import QtQuick
import org.kde.plasma.workspace.dbus as DBus

Rectangle {
    id: view
    color: "#0c111d"
    clip: true
    required property bool attached
    required property string outputName
    required property bool covered
    required property bool sleeping
    required property bool videoSupported
    property url poster

    readonly property string serviceName: "io.github.kodkalcor.WallpaperDesk"
    readonly property string token: Date.now().toString(36) + "." + Math.random().toString(36).slice(2)
    readonly property string visibilityState: !attached ? "leave" : sleeping ? "hidden" : covered ? "covered" : "visible"
    property bool initialized: false
    property int query: 0
    property var current: null
    property var staging: null
    property var wanted: ({})
    property int rejected: 0

    Image {
        anchors.fill: parent
        asynchronous: true
        cache: false
        fillMode: Image.PreserveAspectCrop
        source: view.current ? "" : view.poster
    }

    Component { id: still; PhotoLayer {} }
    Component { id: movie; VideoLayer {} }

    DBus.DBusServiceWatcher {
        id: controller
        busType: DBus.BusType.Session
        watchedService: view.serviceName
        onRegisteredChanged: {
            if (registered) view.request()
            else view.reset()
        }
    }

    DBus.SignalWatcher {
        busType: DBus.BusType.Session
        service: view.serviceName
        path: "/io/github/kodkalcor/WallpaperDesk"
        iface: "io.github.kodkalcor.WallpaperDesk.Desktop1"
        function dbusrefreshed() { view.request() }
    }

    function call(method, args, success, failure) {
        DBus.SessionBus.asyncCall({
            service: serviceName, path: "/io/github/kodkalcor/WallpaperDesk",
            iface: "io.github.kodkalcor.WallpaperDesk.Desktop1", member: method,
            arguments: args, signature: method === "State" ? "(sss)" : "(ssss)"
        }, success, failure)
    }

    function report(layer, ok) {
        if (layer !== staging && layer !== current) return
        const duration = Math.max(0, Math.round(layer.duration))
        call("Report", [token, String(layer.key), ok ? "ready" : "error",
            String(duration <= 86400000 ? duration : 0)], () => {}, () => {})
        if (!ok) {
            rejected = layer.key
            discard(layer)
            return
        }
        apply()
    }

    function discard(layer) {
        if (!layer) return
        if (layer === staging) staging = null
        if (layer === current) current = null
        layer.hold = true
        layer.destroy()
    }

    function reset() {
        ++query
        wanted = {}
        rejected = 0
        discard(staging)
        discard(current)
    }

    function request() {
        if (!initialized || !controller.registered) return
        const generation = ++query
        call("State", [token, outputName, visibilityState], answer => {
            if (generation !== query) return
            try {
                const state = JSON.parse(answer.value)
                if (!state.id || !Number.isInteger(state.id) || state.id < 1 ||
                        !/^file:\/\/\/(?!\/)([a-zA-Z0-9._/~\-]|%[0-9A-F]{2})+$/.test(state.url)) {
                    reset()
                    return
                }
                wanted = state
                apply()
            } catch (error) {
                console.warn("WallpaperDesk could not display a local item", error.message)
                reset()
            }
        }, () => { if (generation === query) reset() })
    }

    function apply() {
        const s = wanted
        if (!s.id) return
        if (staging && staging.key !== s.id) discard(staging)
        if (current && current.key !== s.id) current.hold = true
        if (current?.key !== s.id && !staging && !s.hold && s.id !== rejected) {
            if (s.video && !videoSupported) {
                // In the raster scene graph a video sink can deliver frames
                // without a corresponding picture in the window.
                rejected = s.id
                call("Report", [token, String(s.id), "error", "0"], () => {}, () => {})
                return
            }
            const component = s.video ? movie : still
            staging = component.createObject(view, { key: s.id, mode: s.fit, receiver: view })
            staging.file = s.url
        }
        if (staging?.primed && s.live) {
            discard(current)
            current = staging
            staging = null
            current.visible = true
        }
        if (current?.key === s.id) {
            current.gain = Math.min(100, Math.max(0, s.gain))
            if (s.video)
                current.unloadSeconds = Number.isInteger(s.unload) && s.unload >= 0 && s.unload <= 3600 ? s.unload : 30
            current.hold = !!s.hold || sleeping
        }
    }

    onOutputNameChanged: request()
    onVisibilityStateChanged: {
        if ((sleeping || !attached) && current) current.hold = true
        request()
    }
    Component.onCompleted: {
        initialized = true
        request()
    }
    Component.onDestruction: {
        initialized = false
        ++query
        if (controller.registered && attached)
            call("State", [token, outputName, "leave"], () => {}, () => {})
    }
}
