import QtQuick
import QtQuick.Effects

// One theme in the gallery: its picture and its name.
Item {
    id: card
    property var theme
    property bool chosen: false
    property bool inUse: false
    property bool keyed: false
    signal clicked()
    signal used()

    readonly property bool broken: !!theme.error
    Accessible.role: Accessible.ListItem
    Accessible.name: theme.name + (inUse ? ", in use" : broken ? ", can't be used: " + theme.error : "")
    Accessible.onPressAction: clicked()

    Rectangle { // the ring round the one that's chosen
        anchors { fill: frame; margins: -4 }
        radius: 16
        color: "transparent"
        border { width: 2; color: card.keyed ? Look.text : Look.primary }
        opacity: card.chosen ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: 160 } }
    }
    Item {
        id: frame
        anchors { left: parent.left; right: parent.right; top: parent.top }
        height: width * 10 / 16
        layer.enabled: true
        layer.effect: MultiEffect { maskEnabled: true; maskSource: mask; maskThresholdMin: .5; maskSpreadAtMin: 1 }
        Rectangle { anchors.fill: parent; color: Look.container }
        Image {
            anchors.fill: parent
            source: card.theme.preview ?? ""
            sourceSize: Qt.size(400, 250)
            fillMode: Image.PreserveAspectCrop
            asynchronous: true
            opacity: status === Image.Ready ? 1 : 0
            scale: area.containsMouse ? 1.06 : 1.015
            Behavior on scale { NumberAnimation { duration: 350; easing.type: Easing.OutCubic } }
            Behavior on opacity { NumberAnimation { duration: 250 } }
        }
        Glyph { anchors.centerIn: parent; visible: card.broken || !card.theme.preview; text: card.broken ? "warning" : card.theme.icon; size: 30; color: card.broken ? Look.error : card.theme.accent || Look.primary }
    }
    Rectangle { id: mask; anchors.fill: frame; radius: 12; visible: false; layer.enabled: true }
    Rectangle {
        visible: card.inUse
        anchors { right: frame.right; top: frame.top; margins: 8 }
        width: 24; height: 24; radius: 12
        color: Look.primary
        Glyph { anchors.centerIn: parent; text: "check"; size: 17; color: Look.ink }
    }
    Text {
        anchors { left: frame.left; right: frame.right; top: frame.bottom; topMargin: 8; leftMargin: 2 }
        text: card.theme.name
        elide: Text.ElideRight
        color: card.chosen ? Look.text : Look.soft
        font { family: Look.font; pixelSize: 13; weight: card.chosen ? Font.DemiBold : Font.Normal }
    }
    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: card.clicked()
        onDoubleClicked: card.used()
    }
}
