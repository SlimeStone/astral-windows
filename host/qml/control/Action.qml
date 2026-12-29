import QtQuick

// A button: an icon, words, or both.
Rectangle {
    id: b
    property string icon
    property string text
    property string hint: text // for screen readers, when there are no words
    property bool main: false
    property bool busy: false
    signal clicked()

    implicitWidth: text ? row.implicitWidth + 34 : height
    implicitHeight: 40
    radius: height / 2
    activeFocusOnTab: enabled
    opacity: enabled || busy ? 1 : .45
    color: main ? Qt.lighter(Look.primary, area.containsMouse && enabled ? 1.12 : 1) : Look.a(Look.text, area.pressed ? .16 : area.containsMouse ? .12 : .07)
    scale: area.pressed ? .97 : 1
    Behavior on color { ColorAnimation { duration: 140 } }
    Behavior on scale { NumberAnimation { duration: 120; easing.type: Easing.OutCubic } }

    Accessible.role: Accessible.Button
    Accessible.name: hint
    Accessible.onPressAction: if (enabled) clicked()
    Keys.onPressed: e => { if (e.key === Qt.Key_Return || e.key === Qt.Key_Enter || e.key === Qt.Key_Space) { b.clicked(); e.accepted = true; } }

    Rectangle {
        anchors { fill: parent; margins: -3 }
        radius: height / 2
        color: "transparent"
        border { width: 2; color: Look.text }
        visible: b.activeFocus && b.Window.window && b.Window.window.byKeys
    }

    Row {
        id: row
        anchors.centerIn: parent
        spacing: 8
        Glyph {
            visible: b.icon && !b.busy
            anchors.verticalCenter: parent.verticalCenter
            text: b.icon
            color: b.main ? Look.ink : Look.text
        }
        Glyph {
            visible: b.busy
            anchors.verticalCenter: parent.verticalCenter
            text: "progress_activity"
            color: b.main ? Look.ink : Look.text
            RotationAnimator on rotation { running: b.busy; from: 0; to: 360; duration: 900; loops: Animation.Infinite }
        }
        Text {
            visible: b.text
            anchors.verticalCenter: parent.verticalCenter
            text: b.text
            color: b.main ? Look.ink : Look.text
            font { family: Look.font; pixelSize: 14; weight: Font.DemiBold }
        }
    }

    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: b.clicked()
    }
}
