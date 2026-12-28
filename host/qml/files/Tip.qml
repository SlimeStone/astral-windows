import QtQuick

Rectangle {
    id: t
    property string text
    property bool shown: false
    property bool ready: false
    parent: win.overlay
    z: 90
    visible: opacity > 0
    opacity: ready && shown && text ? 1 : 0
    Behavior on opacity { NumberAnimation { duration: 120 } }
    width: label.implicitWidth + 20
    height: 30
    radius: 9
    color: Qt.rgba(0, 0, 0, .8)
    border.color: Qt.rgba(1, 1, 1, .1)
    onShownChanged: {
        if (shown) wait.start(); else { wait.stop(); ready = false; }
    }
    Timer {
        id: wait
        interval: 500
        onTriggered: {
            const p = t.owner.mapToItem(win.overlay, t.owner.width / 2, t.owner.height);
            t.x = Math.max(1, Math.min(win.overlay.width - t.width - 1, p.x - t.width / 2));
            t.y = p.y + 4;
            t.ready = true;
        }
    }
    property Item owner
    Text { id: label; anchors.centerIn: parent; text: t.text; color: "white"; font.family: Look.font; font.pixelSize: Look.size }
}
