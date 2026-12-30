import QtQuick

Rectangle {
    id: photo
    readonly property bool movieLayer: false
    color: "#0c111d"
    layer.enabled: visible && opacity > 0 && opacity < 1
    required property int key
    required property int mode
    required property var receiver
    property url file
    property bool hold: true
    property real gain: 0
    readonly property int duration: 0
    property bool primed: false
    anchors.fill: parent
    visible: false
    Image {
        anchors.fill: parent
        asynchronous: true
        autoTransform: true
        cache: false
        source: photo.file
        sourceSize: photo.mode === 3 ? Qt.size(-1, -1) : Qt.size(Math.max(1, width * Screen.devicePixelRatio),
                                                                 Math.max(1, height * Screen.devicePixelRatio))
        fillMode: [Image.PreserveAspectCrop, Image.PreserveAspectFit, Image.Stretch, Image.Pad][photo.mode]
        onStatusChanged: {
            photo.primed = status === Image.Ready
            if (photo.primed || status === Image.Error) photo.receiver.report(photo, photo.primed)
        }
    }
}
