import QtQuick

// A headerbar button: 34 px, round, with a tooltip.
Rectangle {
    id: b
    property string icon
    property string tip
    property bool checked: false
    property bool on: true
    property bool filled: false
    signal pressed(var mouse)
    signal clicked()
    implicitWidth: 34
    implicitHeight: 34
    radius: height / 2
    color: checked ? Look.a(Look.primary, .30) : area.pressed && on ? Look.a(Look.primary, .28) : area.containsMouse && on ? Look.a(Look.primary, .18) : filled ? Qt.rgba(1, 1, 1, .1) : "transparent"
    Behavior on color { ColorAnimation { duration: 200; easing.type: Easing.OutQuad } }
    Sym { anchors.centerIn: parent; name: b.icon; color: Look.a(Look.text, b.on ? 1 : .35) }
    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: true
        onPressed: m => { if (b.on) b.pressed(m); }
        onClicked: if (b.on) b.clicked()
    }
    Tip { owner: b; text: b.tip; shown: area.containsMouse && !area.pressed }
}
