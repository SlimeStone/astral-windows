import QtQuick
import QtQuick.Effects

// A dialog: a question, maybe with a name to type.
Item {
    id: d
    parent: win.overlay
    anchors.fill: parent
    z: 60
    visible: card.opacity > 0
    property bool shown: false
    property string title
    property string body
    property string yes: "OK"
    property bool danger: false
    property bool typing: false
    property string problem
    property var act: null

    // act(name) returns a problem to show, or nothing when done.
    function ask(o) {
        title = o.title; body = o.body ?? ""; yes = o.yes; danger = !!o.danger; typing = o.name !== undefined; act = o.act; problem = "";
        shown = true;
        if (typing) {
            field.text = o.name;
            field.forceActiveFocus();
            const dot = o.name.lastIndexOf(".");
            if (o.stem && dot > 0) field.select(0, dot); else field.selectAll();
        } else keys.forceActiveFocus();
    }
    function close() { shown = false; win.focusFiles(); }
    function done() {
        const p = act ? act(typing ? field.text : undefined) : "";
        if (p) problem = p; else close();
    }
    Rectangle { anchors.fill: parent; color: "black"; opacity: d.shown ? .35 : 0; Behavior on opacity { NumberAnimation { duration: 180 } } }
    MouseArea { anchors.fill: parent; enabled: d.shown; acceptedButtons: Qt.AllButtons; hoverEnabled: true; onWheel: w => w.accepted = true; onClicked: d.close() }
    Item { id: keys; Keys.onEscapePressed: d.close(); Keys.onReturnPressed: d.done(); Keys.onEnterPressed: d.done() }
    RectangularShadow { anchors.fill: card; radius: 18; blur: 40; offset.y: 8; color: Qt.rgba(0, 0, 0, .6); opacity: card.opacity }
    Rectangle {
        id: card
        anchors.centerIn: parent
        width: Math.min(380, d.width - 40)
        height: inner.implicitHeight + 48
        radius: 18
        color: Look.low
        border.color: Look.a(Look.primary, .30)
        opacity: d.shown ? 1 : 0
        scale: d.shown ? 1 : .94
        Behavior on opacity { NumberAnimation { duration: 160 } }
        Behavior on scale { NumberAnimation { duration: 260; easing.type: Easing.OutBack; easing.overshoot: 1 } }
        MouseArea { anchors.fill: parent }
        Column {
            id: inner
            x: 24; y: 24
            width: parent.width - 48
            spacing: 14
            Text { width: parent.width; horizontalAlignment: Text.AlignHCenter; text: d.title; wrapMode: Text.Wrap; color: Look.text; font { family: Look.font; pixelSize: 18; weight: Font.ExtraBold } }
            Text { visible: !!d.body; width: parent.width; horizontalAlignment: Text.AlignHCenter; text: d.body; wrapMode: Text.Wrap; color: Look.a(Look.text, .8); font { family: Look.font; pixelSize: Look.size } }
            Rectangle {
                visible: d.typing
                width: parent.width; height: 36; radius: 18
                color: Look.a(Look.lowest, .6)
                border { color: field.activeFocus ? Look.primary : Look.a(Look.primary, .35); width: field.activeFocus ? 2 : 1 }
                Field { id: field; anchors { fill: parent; leftMargin: 14; rightMargin: 14 } onAccepted: d.done(); onTextEdited: d.problem = ""; Keys.onEscapePressed: d.close() }
            }
            Text { visible: !!d.problem; width: parent.width; text: d.problem; wrapMode: Text.Wrap; color: Look.c.error ?? "#ffb4ab"; font { family: Look.font; pixelSize: 12 } }
            Row {
                spacing: 12
                Repeater {
                    model: [["Cancel", false], [d.yes, true]]
                    Rectangle {
                        id: b
                        required property var modelData
                        width: (inner.width - 12) / 2; height: 38; radius: 19
                        color: modelData[1] ? (d.danger ? Look.a(Look.c.error_container ?? "#c32220", hit.containsMouse ? 1 : .85) : Look.a(Look.primary, hit.containsMouse ? 1 : .88)) : Qt.rgba(1, 1, 1, hit.containsMouse ? .15 : .10)
                        Behavior on color { ColorAnimation { duration: 160 } }
                        Text { anchors.centerIn: parent; text: b.modelData[0]; color: b.modelData[1] ? (d.danger ? "white" : Look.c.on_primary ?? "black") : Look.text; font { family: Look.font; pixelSize: Look.size; weight: Font.Bold } }
                        MouseArea { id: hit; anchors.fill: parent; hoverEnabled: true; onClicked: b.modelData[1] ? d.done() : d.close() }
                    }
                }
            }
        }
    }
}
