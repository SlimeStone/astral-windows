import QtQuick

// A setting: what it is, a word about it, and a switch.
Item {
    id: t
    property string title
    property string note
    property bool on: false
    signal toggled(bool on)

    implicitHeight: 48
    activeFocusOnTab: true
    Accessible.role: Accessible.CheckBox
    Accessible.name: title
    Accessible.description: note
    Accessible.checkable: true
    Accessible.checked: on
    Accessible.onToggleAction: toggled(!on)
    Accessible.onPressAction: toggled(!on)
    Keys.onPressed: e => { if (e.key === Qt.Key_Return || e.key === Qt.Key_Enter || e.key === Qt.Key_Space) { t.toggled(!t.on); e.accepted = true; } }

    Rectangle {
        anchors { fill: parent; leftMargin: -10; rightMargin: -10 }
        radius: 12
        color: Look.a(Look.text, area.containsMouse ? .05 : 0)
        border { width: t.activeFocus && t.Window.window && t.Window.window.byKeys ? 2 : 0; color: Look.text }
        Behavior on color { ColorAnimation { duration: 140 } }
    }
    Column {
        anchors { left: parent.left; right: track.left; rightMargin: 12; verticalCenter: parent.verticalCenter }
        spacing: 1
        Text { width: parent.width; elide: Text.ElideRight; text: t.title; color: Look.text; font { family: Look.font; pixelSize: 14 } }
        Text { width: parent.width; elide: Text.ElideRight; text: t.note; color: Look.a(Look.soft, .75); font { family: Look.font; pixelSize: 12 } }
    }
    Rectangle {
        id: track
        anchors { right: parent.right; verticalCenter: parent.verticalCenter }
        width: 40; height: 22; radius: 11
        color: t.on ? Look.primary : Look.a(Look.text, .1)
        border { width: t.on ? 0 : 1; color: Look.a(Look.text, .35) }
        Behavior on color { ColorAnimation { duration: 180 } }
        Rectangle {
            width: t.on ? 16 : 12; height: width; radius: width / 2
            anchors.verticalCenter: parent.verticalCenter
            x: t.on ? parent.width - width - 3 : 5
            color: t.on ? Look.ink : Look.soft
            Behavior on x { NumberAnimation { duration: 200; easing.type: Easing.OutBack } }
            Behavior on width { NumberAnimation { duration: 160 } }
        }
    }
    MouseArea { id: area; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: t.toggled(!t.on) }
}
