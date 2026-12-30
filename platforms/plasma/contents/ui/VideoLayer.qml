import QtQuick
import QtMultimedia

Item {
    id: movie
    required property int key
    required property int mode
    required property var receiver
    property url file
    property bool hold: true
    property int gain: 0
    property bool primed: false
    property bool released: false
    property int unloadSeconds: 30
    property int saved: 0
    readonly property int duration: player.duration
    readonly property bool running: player.playbackState === MediaPlayer.PlayingState
    anchors.fill: parent
    visible: false

    VideoOutput {
        id: display
        anchors.centerIn: parent
        width: movie.mode === 3 && sourceRect.width > 0 ? sourceRect.width / Screen.devicePixelRatio : movie.width
        height: movie.mode === 3 && sourceRect.height > 0 ? sourceRect.height / Screen.devicePixelRatio : movie.height
        fillMode: [VideoOutput.PreserveAspectCrop, VideoOutput.PreserveAspectFit,
                   VideoOutput.Stretch, VideoOutput.PreserveAspectFit][movie.mode]
        endOfStreamPolicy: VideoOutput.KeepLastFrame
    }

    AudioOutput {
        id: speaker
        volume: movie.gain / 100
        muted: movie.hold || !movie.visible || movie.gain === 0
    }

    MediaPlayer {
        id: player
        videoOutput: display
        audioOutput: movie.gain > 0 ? speaker : null
        loops: MediaPlayer.Infinite
        onErrorOccurred: movie.receiver.report(movie, false)
        onMediaStatusChanged: {
            if (mediaStatus === MediaPlayer.LoadedMedia && movie.saved > 0) {
                if (seekable) position = movie.saved
                movie.saved = 0
            }
        }
    }

    // Disconnect as soon as the first frame arrives. The scene graph and
    // multimedia backend then own every subsequent frame.
    Connections {
        target: movie.primed ? null : display.videoSink
        function onVideoFrameChanged() {
            if (movie.primed || !player.hasVideo) return
            movie.primed = true
            player.pause()
            movie.scheduleUnload()
            movie.receiver.report(movie, true)
        }
    }

    Timer {
        id: unload
        interval: Math.max(1, movie.unloadSeconds) * 1000
        onTriggered: {
            if (!movie.hold || !movie.unloadSeconds || movie.released) return
            movie.saved = Math.max(0, player.position)
            movie.released = true
            player.stop()
            player.source = ""
        }
    }

    function scheduleUnload() {
        if (primed && hold && unloadSeconds && !released) unload.restart()
        else unload.stop()
    }

    onUnloadSecondsChanged: scheduleUnload()
    onFileChanged: {
        if (file.toString()) {
            player.source = file
            player.play()
        }
    }
    onHoldChanged: {
        if (hold) {
            player.pause()
            scheduleUnload()
        } else {
            unload.stop()
            if (released) {
                released = false
                player.source = file
            }
            player.play()
        }
    }
    Component.onDestruction: player.stop()
}
