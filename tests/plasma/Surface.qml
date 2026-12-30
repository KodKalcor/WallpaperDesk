// Drives the production wallpaper surface in an isolated D-Bus session.
import QtQuick
import "../../platforms/plasma/contents/ui" as Desk

Item {
    id: test
    width: 640
    height: 360
    Desk.DesktopView {
        id: first
        width: test.width / 2
        height: test.height
        attached: true
        // This offscreen test exercises the sink and scheduler, without
        // requiring a compositor. The last video simulates a raster view.
        videoSupported: test.phase < 6
        outputName: "screen-A"
        sleeping: false
        covered: false
        onCurrentChanged: if (current) console.log("WD_VIEW", current.key, current.duration, current.mode)
        onWantedChanged: if (wanted.id) console.log("WD_STATE", wanted.id, wanted.hold, wanted.gain, wanted.live)
    }
    Desk.DesktopView {
        id: second
        x: test.width / 2
        width: test.width / 2
        height: test.height
        attached: true
        // This offscreen test exercises the sink and scheduler, without
        // requiring a compositor. The last video simulates a raster view.
        videoSupported: test.phase < 6
        outputName: "screen-B"
        onCurrentChanged: if (current) console.log("WD_VIEW_B", current.key, current.duration, current.mode)
        onWantedChanged: if (wanted.id) console.log("WD_STATE_B", wanted.id, wanted.hold, wanted.gain, wanted.live)
        sleeping: false
        covered: false
    }

    property int phase: 0
    property var oldSpeaker: null
    Timer {
        running: true
        repeat: true
        interval: 100
        onTriggered: {
            const a = first.current, b = second.current
            if (test.phase === 7 && !a && !b) {
                console.log("WD_PLASMA_CLEARED")
                Qt.quit()
                return
            }
            if (!a || !b || a.key !== b.key) return
            if (test.phase === 0 && a.key === 2 && a.running && b.running && a.gain + b.gain === 31) {
                test.oldSpeaker = a.gain ? first : second
                test.oldSpeaker.covered = true
                test.phase = 1
            } else if (test.phase === 1) {
                const silent = test.oldSpeaker.current
                const audible = test.oldSpeaker === first ? b : a
                if (!silent || silent.running || silent.gain || !audible.running || audible.gain !== 31) return
                console.log("WD_PLASMA_SINGLE_SPEAKER")
                first.sleeping = second.sleeping = true
                test.phase = 2
            } else if (test.phase === 2 && !a.running && !b.running && !a.gain && !b.gain &&
                       a.unloadSeconds === 2 && b.unloadSeconds === 2) {
                console.log("WD_PLASMA_BOTH_PAUSED")
                test.phase = 20
            } else if (test.phase === 20 && !a.unloadSeconds && !b.unloadSeconds) {
                console.log("WD_PLASMA_MANUAL")
                test.phase = 21
            } else if (test.phase === 21 && a.unloadSeconds === 2 && b.unloadSeconds === 2) {
                if (a.released || b.released) return
                console.log("WD_PLASMA_PINNED")
                test.phase = 3
            } else if (test.phase === 3 && a.released && b.released) {
                console.log("WD_PLASMA_DECODERS_RELEASED")
                test.oldSpeaker.covered = false
                first.sleeping = second.sleeping = false
                test.phase = 4
            } else if (test.phase === 4 && a.running && b.running && a.gain + b.gain === 31) {
                console.log("WD_PLASMA_RESUMED")
                test.phase = 5
            } else if (test.phase === 5 && a.key === 3 && b.key === 3) {
                console.log("WD_PLASMA_DUAL_PASS")
                test.phase = 6
            } else if (test.phase === 6 && a.key === 5 && b.key === 5) {
                console.log("WD_PLASMA_SKIPPED_VIDEO")
                test.phase = 7
            }
        }
    }
    Timer { running: true; interval: 73000; onTriggered: Qt.quit() }
    Component.onCompleted: console.log("WD_QML_LISTENER")
}
