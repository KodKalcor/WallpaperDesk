// Drives the installed QML components on a private session bus.
import QtQuick
import "../../platforms/plasma/contents/ui" as Desk

Item {
    id: test
    width: 640
    height: 360
    property int phase: 0
    property double mark: 0
    property int held: 0
    property int amount: 0
    property int shots: 0
    property int previous: -1
    property int changes: 0
    Desk.DesktopView {
        id: first
        anchors.fill: parent
        attached: true
        outputName: "screen-A"
        sleeping: false
        covered: false
        videoSupported: true
        onAmountChanged: if (amount >= 0) ++test.changes
    }
    Timer {
        interval: 50
        repeat: true
        running: true
        onTriggered: {
            const a = first.current, b = first.staging
            if (test.phase === 7 && !a && !b) {
                console.log("WD_BLEND_STOPPED")
                Qt.quit()
                return
            }
            if (!a) return
            if (test.phase === 0 && a.running && a.position > 600 && a.gain === 60) {
                test.mark = Date.now()
                first.covered = true
                test.phase = 1
            } else if (test.phase === 1 && a.released && !a.running && !a.gain &&
                       Date.now() - test.mark > 6850) {
                console.log("WD_BLEND_UNLOADED", a.saved)
                first.covered = false
                test.phase = 2
            } else if (test.phase === 2 && b?.running && a.running && b.opacity > 0.15 &&
                       b.opacity < 0.8 && b.visible && a.gain > 0 && b.gain > 0) {
                console.log("WD_BLEND_TIMES", a.position, b.position, a.gain, b.gain, b.opacity)
                if (Math.abs(a.position - b.position - 6000) > 400 ||
                        Math.abs(a.gain + b.gain - 60) > 0.01 || a.position < 7000 ||
                        b.position < 1000 || b.position > 3300) {
                    console.log("WD_BLEND_TIMING_FAILED")
                    Qt.quit()
                    return
                }
                test.phase = 3
                console.log("WD_BLEND_RESTORED")
            } else if (test.phase === 3 && b && !a.running && !b.running && a.hold && b.hold &&
                       !a.gain && !b.gain && !a.unloadSeconds && !b.unloadSeconds) {
                test.held = b.position
                test.amount = first.amount
                test.phase = 4
                test.mark = Date.now()
            } else if (test.phase === 4 && b && Date.now() - test.mark > 650) {
                if (Math.abs(test.held - b.position) > 70 || test.amount !== first.amount) {
                    console.log("WD_BLEND_PAUSE_FAILED")
                    Qt.quit()
                    return
                }
                console.log("WD_BLEND_HELD", b.position, b.opacity)
                test.phase = 5
            } else if (test.phase === 5 && b?.running && a.running) {
                if (first.amount < test.previous) {
                    console.log("WD_BLEND_REVERSED")
                    Qt.quit()
                    return
                }
                test.previous = first.amount
                if (b.position > test.held + 150 && Math.abs(a.gain + b.gain - 60) <= 0.01)
                    ++test.shots
                if (test.shots > 4 && test.changes > 10) test.phase = 6
            } else if (test.phase === 6 && a.running && !b && a.gain === 60 &&
                       a.position >= 3800 && a.position < 5400 && a.opacity === 1) {
                console.log("WD_BLEND_PROMOTED", a.position, test.changes)
                test.phase = 7
            }
        }
    }
    Timer {
        interval: 26000
        running: true
        onTriggered: {
            console.log("WD_BLEND_TIMEOUT", test.phase, first.amount, test.changes,
                        first.current?.position, first.staging?.position)
            Qt.quit()
        }
    }
    Component.onCompleted: console.log("WD_BLEND_LISTENER")
}
