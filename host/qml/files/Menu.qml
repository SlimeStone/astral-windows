import QtQuick
import QtQuick.Effects

// A popover: entries are {text, key, on, checked, run} or null for a line.
Item {
    id: m
    parent: win.overlay
    anchors.fill: parent
    z: 50
    visible: box.opacity > 0
    property var entries: []
    property bool shown: false
    property int at: -1

    function open(list, x, y, centred) {
        entries = list;
        at = -1;
        let w = 0;
        for (const e of list) if (e) w = Math.max(w, metrics.advanceWidth(e.text) + (e.key ? metrics.advanceWidth(e.key) + 24 : 0) + (e.checked !== undefined ? 26 : 0));
        box.width = Math.max(180, Math.ceil(w) + 38);
        const h = column.implicitHeight + 12;
        box.x = Math.max(2, Math.min(width - box.width - 2, centred ? x - box.width / 2 : x));
        box.y = Math.max(2, y + h > height - 2 ? Math.min(height - h - 2, y) : y);
        shown = true;
        keys.forceActiveFocus();
    }
    function close() { if (shown) { shown = false; win.focusFiles(); } }
    function step(d) {
        let i = at;
        for (let n = 0; n < entries.length; n++) {
            i = (i + d + entries.length) % entries.length;
            if (entries[i] && entries[i].on !== false) { at = i; return; }
        }
    }
    function go(e) { if (!e || e.on === false) return; close(); e.run(); }

    FontMetrics { id: metrics; font.family: Look.font; font.pixelSize: Look.size }
    Item {
        id: keys
        Keys.onEscapePressed: m.close()
        Keys.onDownPressed: m.step(1)
        Keys.onUpPressed: m.step(-1)
        Keys.onReturnPressed: m.go(m.entries[m.at])
        Keys.onEnterPressed: m.go(m.entries[m.at])
    }
    MouseArea { anchors.fill: parent; enabled: m.shown; acceptedButtons: Qt.AllButtons; onPressed: m.close(); onWheel: w => w.accepted = true }
    RectangularShadow { anchors.fill: box; radius: 16; blur: 18; offset.y: 4; color: Qt.rgba(0, 0, 0, .45); opacity: box.opacity }
    Rectangle {
        id: box
        height: column.implicitHeight + 12
        radius: 16
        color: Look.a(Look.low, .97)
        border.color: Look.a(Look.primary, .30)
        opacity: m.shown ? 1 : 0
        scale: m.shown ? 1 : .97
        transformOrigin: Item.Top
        Behavior on opacity { NumberAnimation { duration: 130; easing.type: Easing.OutQuad } }
        Behavior on scale { NumberAnimation { duration: 160; easing.type: Easing.OutCubic } }
        MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons }
        Column {
            id: column
            x: 6; y: 6
            width: parent.width - 12
            Repeater {
                model: m.entries
                Item {
                    id: row
                    required property var modelData
                    required property int index
                    readonly property bool line: !modelData
                    readonly property bool on: !line && modelData.on !== false
                    width: column.width
                    height: line ? 13 : 32
                    Rectangle { visible: row.line; anchors.verticalCenter: parent.verticalCenter; width: parent.width; height: 1; color: Qt.rgba(1, 1, 1, .12) }
                    Rectangle { visible: !row.line; anchors.fill: parent; radius: 9; color: Qt.rgba(1, 1, 1, row.on && m.at === row.index ? .10 : 0) }
                    Text {
                        visible: !row.line
                        x: 12; anchors.verticalCenter: parent.verticalCenter
                        text: row.line ? "" : row.modelData.text
                        color: Look.a(Look.text, row.on ? 1 : .5)
                        font.family: Look.font; font.pixelSize: Look.size
                    }
                    Text {
                        visible: !row.line && !!row.modelData.key
                        anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter }
                        text: row.line ? "" : row.modelData.key ?? ""
                        color: Look.a(Look.text, row.on ? .55 : .35)
                        font.family: Look.font; font.pixelSize: Look.size
                    }
                    Sym { visible: !row.line && row.modelData.checked === true; name: "object-select"; anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter } }
                    MouseArea { anchors.fill: parent; enabled: !row.line; hoverEnabled: true; onEntered: m.at = row.index; onClicked: m.go(row.modelData) }
                }
            }
        }
    }
}
