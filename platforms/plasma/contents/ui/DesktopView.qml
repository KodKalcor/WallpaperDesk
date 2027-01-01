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
    property int amount: -1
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
        function dbusblend(from, to, value) {
            // Plasma preserves D-Bus integer types as boxed values in QML.
            const weight = Number(value)
            if (view.wanted.base?.id !== Number(from) || view.wanted.id !== Number(to) ||
                    !Number.isInteger(weight) || weight < 0 || weight > 65536) return
            view.amount = weight
            view.adjust()
        }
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
        amount = -1
        rejected = 0
        discard(staging)
        discard(current)
    }

    function valid(s) {
        return s && Number.isInteger(s.id) && s.id > 0 && s.id <= 2147483647 &&
            Number.isInteger(s.fit) && s.fit >= 0 && s.fit <= 3 &&
            /^file:\/\/\/(?!\/)([a-zA-Z0-9._/~\-]|%[0-9A-F]{2})+$/.test(s.url)
    }

    function request() {
        if (!initialized || !controller.registered) return
        const generation = ++query
        call("State", [token, outputName, visibilityState], answer => {
            if (generation !== query) return
            try {
                const state = JSON.parse(answer.value)
                if (!valid(state) || (state.base && !valid(state.base))) {
                    reset()
                    return
                }
                const blend = Number.isInteger(state.blend) ? state.blend : -1
                amount = state.id === wanted.id && state.base ? Math.max(blend, amount) : blend
                wanted = state
                apply()
            } catch (error) {
                console.warn("WallpaperDesk could not display a local item", error.message)
                reset()
            }
        }, () => { if (generation === query) reset() })
    }

    function createLayer(s, back) {
        if (s.id === rejected) return
        if (s.video && !videoSupported) {
            rejected = s.id
            call("Report", [token, String(s.id), "error", "0"], () => {}, () => {})
            return
        }
        const component = s.video ? movie : still
        const layer = component.createObject(view, { key: s.id, mode: s.fit, receiver: view })
        if (back) staging = layer
        else current = layer
        if (s.video) {
            layer.unloadSeconds = 0
            layer.seekRevision = s.seek || 0
            if (Number.isInteger(s.position) && s.position > 0 && s.position <= 86400000)
                layer.saved = s.position
        }
        layer.file = s.url
    }

    function apply() {
        const s = wanted
        if (!s.id) return
        const front = s.live ? s : s.base
        if (staging?.primed && staging.key === front?.id) {
            discard(current)
            current = staging
            staging = null
        }
        if (staging && staging.key !== s.id) discard(staging)
        if (!s.hold && !sleeping) {
            // A second output can join while both layers are already live.
            if (s.base && current?.key !== s.base.id) {
                discard(current)
                createLayer(s.base, false)
            }
            if (current?.key !== s.id && !staging) createLayer(s, true)
        }
        if (current?.movieLayer && front?.id === current.key)
            current.synchronize(front.seek, front.position)
        if (staging?.movieLayer && staging.key === s.id)
            staging.synchronize(s.seek, s.position)
        adjust()
    }

    function adjust() {
        const s = wanted
        if (!s.id) return
        const front = s.live ? s : s.base
        const hold = !!s.hold || sleeping || !attached
        const gain = hold ? 0 : Math.min(100, Math.max(0, s.gain))
        const unload = (hold && Number.isInteger(s.unload) && s.unload >= 0 && s.unload <= 3600)
            ? s.unload : 0
        const mixing = !!s.base && amount >= 0 && staging?.primed && current?.primed
        const weight = mixing ? Math.min(1, amount / 65536) : 0
        if (current) {
            const live = current.key === front?.id && current.primed
            current.opacity = 1
            current.visible = current.primed
            current.gain = live ? gain * (1 - weight) : 0
            if (current.movieLayer) {
                current.audible = live && gain > 0
                current.unloadSeconds = unload
            }
            current.hold = hold || !live || front?.playing === 0
        }
        if (staging) {
            staging.gain = gain * weight
            staging.opacity = weight
            staging.visible = !!mixing
            if (staging.movieLayer) {
                staging.audible = gain > 0
                staging.unloadSeconds = unload
            }
            staging.hold = hold || !mixing || s.playing === 0
        }
    }

    onOutputNameChanged: request()
    onVisibilityStateChanged: {
        if ((sleeping || !attached) && current) current.hold = true
        if ((sleeping || !attached) && staging) staging.hold = true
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
