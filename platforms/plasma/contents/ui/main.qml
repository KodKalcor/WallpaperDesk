import QtQuick
import org.kde.plasma.plasmoid
import org.kde.plasma.workspace.dbus as DBus
import org.kde.taskmanager as Tasks

WallpaperItem {
    id: wallpaper

    // A settings preview and the lock screen must not turn on the decoder
    // or claim sound from the desktop wallpaper.
    readonly property bool desktop: Qt.application.name === "plasmashell"
        && Screen.width > 0 && width >= Screen.width * 0.75 && height >= Screen.height * 0.75
    property bool locked: false

    Tasks.ActivityInfo { id: activities }
    Tasks.TasksModel {
        id: covering
        screenGeometry: Qt.rect(wallpaper.Screen.virtualX, wallpaper.Screen.virtualY,
                                wallpaper.Screen.width, wallpaper.Screen.height)
        filterByScreen: true
        filterByCurrentVirtualDesktop: true
        activity: activities.currentActivity
        filterByActivity: true
        filterMinimized: true
        filterNotMaximized: true
        filterHidden: true
    }

    DBus.SignalWatcher {
        busType: DBus.BusType.Session
        service: "org.freedesktop.ScreenSaver"
        path: "/ScreenSaver"
        iface: "org.freedesktop.ScreenSaver"
        function dbusActiveChanged(active) { wallpaper.locked = !!active }
    }

    DesktopView {
        anchors.fill: parent
        attached: wallpaper.desktop && GraphicsInfo.api !== GraphicsInfo.Unknown
        videoSupported: GraphicsInfo.api !== GraphicsInfo.Software
        poster: Qt.resolvedUrl("../images/idle.png")
        outputName: wallpaper.Screen.name
        covered: covering.count > 0
        sleeping: wallpaper.locked || !wallpaper.visible || !wallpaper.Window.window?.visible
    }

    Component.onCompleted: {
        DBus.SessionBus.asyncCall({
            service: "org.freedesktop.ScreenSaver", path: "/ScreenSaver",
            iface: "org.freedesktop.ScreenSaver", member: "GetActive"
        }, answer => { wallpaper.locked = !!answer.value }, () => {})
    }
}
