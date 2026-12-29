import QtQuick

Image {
    id: photo
    required property int key
    required property int mode
    required property var receiver
    property url file
    property bool hold: true
    property int gain: 0
    readonly property int duration: 0
    property bool primed: false
    anchors.fill: parent
    visible: false
    asynchronous: true
    autoTransform: true
    cache: false
    source: file
    sourceSize: mode === 3 ? Qt.size(-1, -1) : Qt.size(Math.max(1, width * Screen.devicePixelRatio),
                                                      Math.max(1, height * Screen.devicePixelRatio))
    fillMode: [Image.PreserveAspectCrop, Image.PreserveAspectFit, Image.Stretch, Image.Pad][mode]
    onStatusChanged: {
        // A late second screen can already have a live snapshot, so publish
        // readiness before the synchronous callback attempts the swap.
        primed = status === Image.Ready
        if (primed || status === Image.Error) receiver.report(photo, primed)
    }
}
