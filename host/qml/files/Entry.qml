import QtQuick
import QtQuick.Effects

// One file, as a tile or as a row.
Item {
    id: e
    property var f: null // name, path, isDir, icon, picture, size, modified, starred
    property bool list: false
    property int icon: 96
    property bool selected: false
    property bool hovered: false
    property bool target: false // something is held over it
    readonly property bool faded: f ? Backend.cut.indexOf(f.path) >= 0 : false
    implicitWidth: icon + 48
    implicitHeight: list ? 44 : 6 + icon + 6 + label.height + 1 + 15 + 7

    // The glow is only outside the box, as a CSS shadow is.
    Loader {
        active: bg.lit > 0
        anchors { fill: bg; margins: -24 }
        opacity: bg.lit
        sourceComponent: Item {
            Item {
                id: glow
                anchors.fill: parent
                RectangularShadow { anchors { fill: parent; margins: 24 } radius: 16; blur: 18; color: Look.a(Look.primary, .35) }
                layer.enabled: true
                visible: false
            }
            Item { id: hole; anchors.fill: parent; layer.enabled: true; visible: false; Rectangle { anchors { fill: parent; margins: 24 } radius: 16 } }
            MultiEffect { anchors.fill: parent; source: glow; maskEnabled: true; maskInverted: true; maskSource: hole; autoPaddingEnabled: false }
        }
    }
    Rectangle {
        id: bg
        property real lit: e.selected || e.target ? 1 : 0
        Behavior on lit { NumberAnimation { duration: 160 } }
        anchors.fill: parent
        radius: 16
        color: Look.a(Look.primary, e.hovered && !e.selected ? .11 : 0)
        border.color: Look.a(Look.primary, e.hovered && !e.selected ? .30 : 0)
        Behavior on color { ColorAnimation { duration: 160 } }
        // 135 degrees across the box, as CSS has it
        Canvas {
            id: slope
            anchors.fill: parent
            visible: bg.lit > 0
            opacity: bg.lit
            property color from: Look.a(Look.primary, .38)
            property color to: Look.a(Look.tertiary, .16)
            onFromChanged: requestPaint()
            onWidthChanged: requestPaint()
            onHeightChanged: requestPaint()
            onVisibleChanged: if (visible) requestPaint()
            onPaint: {
                const g = getContext("2d"), w = width, h = height, r = 15.5, k = (w + h) / 4;
                g.reset();
                const l = g.createLinearGradient(w / 2 - k, h / 2 - k, w / 2 + k, h / 2 + k);
                l.addColorStop(0, from); l.addColorStop(1, to);
                g.fillStyle = l;
                g.roundedRect(.5, .5, w - 1, h - 1, r, r);
                g.fill();
            }
        }
        Rectangle { anchors.fill: parent; radius: 16; color: "transparent"; border.color: Look.primary; opacity: bg.lit; visible: bg.lit > 0 }
    }

    Item {
        id: pic
        readonly property int side: e.list ? 32 : e.icon
        x: e.list ? 6 : (e.width - side) / 2
        y: 6
        width: side; height: side
        opacity: e.faded ? .45 : 1
        readonly property bool thumbed: thumb.status === Image.Ready
        Image {
            id: glyph
            anchors.fill: parent
            visible: !pic.thumbed
            source: e.f && e.f.icon ? "image://files/" + encodeURIComponent(pic.side + "/" + e.f.icon) : ""
            sourceSize: Qt.size(pic.side, pic.side)
            layer.enabled: !e.list && !pic.thumbed && (e.hovered || e.selected)
            layer.effect: MultiEffect { shadowEnabled: true; shadowColor: Look.primary; shadowOpacity: .75; shadowBlur: .5; blurMax: 18; shadowHorizontalOffset: 0; shadowVerticalOffset: 0; autoPaddingEnabled: true }
        }
        RectangularShadow { visible: pic.thumbed; anchors.fill: ring; blur: 12; offset.y: 4; color: Qt.rgba(0, 0, 0, .5) }
        Rectangle { id: ring; visible: pic.thumbed; anchors.centerIn: parent; width: thumb.paintedWidth + 2; height: thumb.paintedHeight + 2; color: "transparent"; border.color: Look.a(Look.primary, .35) }
        Image {
            id: thumb
            anchors.fill: parent
            fillMode: Image.PreserveAspectFit
            asynchronous: true
            source: e.f && e.f.picture ? "image://thumb/" + encodeURIComponent(e.f.path) : ""
            sourceSize: Qt.size(pic.side, pic.side)
        }
        Sym { visible: !e.list && !!e.f && !!e.f.starred; name: "starred"; color: Look.tertiary; anchors { right: parent.right; top: parent.top } }
    }

    Text {
        id: label
        visible: !e.list
        y: 6 + e.icon + 6
        x: 4
        width: parent.width - 8
        horizontalAlignment: Text.AlignHCenter
        text: e.f?.name ?? ""
        textFormat: Text.PlainText
        wrapMode: Text.WrapAtWordBoundaryOrAnywhere
        maximumLineCount: e.selected ? 6 : 3
        elide: Text.ElideRight
        color: Look.text
        font { family: Look.font; pixelSize: Look.size }
    }
    Text {
        visible: !e.list
        anchors { horizontalCenter: parent.horizontalCenter; top: label.bottom; topMargin: 1 }
        text: e.f?.size ?? ""
        color: Look.a(Look.text, .55)
        font { family: Look.font; pixelSize: 11 }
    }

    component Cell: Text {
        visible: e.list
        anchors.verticalCenter: parent.verticalCenter
        color: Look.a(Look.text, .55)
        textFormat: Text.PlainText
        elide: Text.ElideRight
        font { family: Look.font; pixelSize: Look.size }
    }
    Cell { x: 44; width: e.width - 44 - 250; text: e.list ? e.f?.name ?? "" : ""; color: Look.text }
    Cell { x: e.width - 238; width: 70; text: e.list ? e.f?.size ?? "" : "" }
    Cell { x: e.width - 166; width: 126; text: e.list ? e.f?.modified ?? "" : "" }
    Sym { visible: e.list; name: e.f && e.f.starred ? "starred" : "non-starred"; color: e.f && e.f.starred ? Look.tertiary : Look.a(Look.text, .35); x: e.width - 31; anchors.verticalCenter: parent.verticalCenter }
}
