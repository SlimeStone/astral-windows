import QtQuick

Item {
    id: s
    property string name
    property color color: Look.text
    property int size: 16
    implicitWidth: size
    implicitHeight: size
    Image {
        anchors.fill: parent
        source: s.name ? "image://symbolic/" + s.name + "/" + Look.hex(s.color) : ""
        sourceSize: Qt.size(s.size, s.size)
        opacity: s.color.a
    }
}
