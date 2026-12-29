import QtQuick
import QtQuick.Shapes

// The switch: a star with a planet round it. Dark while Windows has the
// screen, lit while Astral does; the planet runs while it changes over.
Item {
    id: o
    property string state_: "off"
    readonly property bool on: state_ === "on"
    readonly property bool busy: state_ === "starting" || state_ === "stopping"
    property bool alive: true // the window is in front: only then does anything move
    property real lit: on ? 1 : state_ === "starting" ? .45 : 0
    signal clicked()

    implicitWidth: 236
    implicitHeight: 236
    activeFocusOnTab: true
    Behavior on lit { NumberAnimation { duration: 900; easing.type: Easing.InOutCubic } }

    Accessible.role: Accessible.Button
    Accessible.name: on ? "Turn Astral off" : "Turn Astral on"
    Accessible.onPressAction: clicked()
    Keys.onPressed: e => { if (e.key === Qt.Key_Return || e.key === Qt.Key_Enter || e.key === Qt.Key_Space) { o.clicked(); e.accepted = true; } }

    component Disc: Shape {
        id: disc
        property real r
        property alias fill: path.fillGradient
        anchors.centerIn: parent
        width: r * 2; height: r * 2
        preferredRendererType: Shape.CurveRenderer
        ShapePath {
            id: path
            strokeWidth: -1
            PathAngleArc { centerX: disc.r; centerY: disc.r; radiusX: disc.r; radiusY: disc.r; startAngle: 0; sweepAngle: 360 }
        }
    }

    // Its light
    Disc {
        r: 190
        opacity: o.lit
        fill: RadialGradient {
            centerX: 190; centerY: 190; centerRadius: 190; focalX: 190; focalY: 190
            GradientStop { position: .2; color: Look.a(Look.primary, .42) }
            GradientStop { position: .5; color: Look.a(Look.primary, .13) }
            GradientStop { position: 1; color: Look.a(Look.primary, 0) }
        }
    }
    // Orbits
    Rectangle { anchors.centerIn: parent; width: 230; height: 230; radius: 115; color: "transparent"; border { width: 1; color: Look.a(Look.text, .09) } }
    Rectangle { anchors.centerIn: parent; width: 192; height: 192; radius: 96; color: "transparent"; border { width: 1.5; color: Look.a(Look.text, .14) } }
    // The planet, and the trail behind it
    Item {
        id: sky
        anchors.centerIn: parent
        width: 192; height: 192
        rotation: -38
        property real speed: o.busy ? 260 : o.on && o.alive ? 13 : 0 // degrees a second
        Behavior on speed { NumberAnimation { duration: 1100; easing.type: Easing.OutCubic } }
        FrameAnimation { running: sky.speed > .01; onTriggered: sky.rotation = (sky.rotation + sky.speed * Math.min(frameTime, .1)) % 360 }
        Shape {
            anchors.fill: parent
            opacity: .25 + .75 * Math.max(o.lit, o.busy ? 1 : 0)
            preferredRendererType: Shape.CurveRenderer
            ShapePath {
                strokeWidth: -1
                fillRule: ShapePath.OddEvenFill
                fillGradient: ConicalGradient {
                    centerX: 96; centerY: 96; angle: 90
                    GradientStop { position: 0; color: Look.primary }
                    GradientStop { position: .45; color: Look.a(Look.tertiary, .25) }
                    GradientStop { position: .7; color: Look.a(Look.tertiary, 0) }
                    GradientStop { position: 1; color: Look.a(Look.tertiary, 0) }
                }
                PathAngleArc { centerX: 96; centerY: 96; radiusX: 97; radiusY: 97; startAngle: 0; sweepAngle: 360 }
                PathAngleArc { centerX: 96; centerY: 96; radiusX: 94; radiusY: 94; startAngle: 0; sweepAngle: 360 }
            }
        }
        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter
            y: -height / 2
            width: 15; height: 15; radius: 8
            color: o.lit > .3 || o.busy ? Look.tertiary : Look.soft
            Behavior on color { ColorAnimation { duration: 500 } }
            border { width: 3; color: Look.lowest }
        }
    }
    // The star
    Item {
        id: star
        anchors.centerIn: parent
        width: 140; height: 140
        scale: area.pressed ? .95 : area.containsMouse ? 1.03 : 1
        Behavior on scale { NumberAnimation { duration: 180; easing.type: Easing.OutCubic } }
        Rectangle {
            anchors.fill: parent
            radius: 70
            color: Look.container
            border { width: 1; color: Look.a(Look.text, .16) }
        }
        Disc {
            r: 70
            opacity: o.lit
            fill: RadialGradient {
                centerX: 70; centerY: 70; centerRadius: 88; focalX: 48; focalY: 38
                GradientStop { position: 0; color: Qt.lighter(Look.tertiary, 1.25) }
                GradientStop { position: .45; color: Look.primary }
                GradientStop { position: 1; color: Qt.darker(Look.primary, 2.2) }
            }
        }
        Glyph {
            anchors.centerIn: parent
            text: "power_settings_new"
            size: 54
            color: Qt.tint(Look.soft, Look.a(Look.ink, o.lit))
        }
        Rectangle {
            anchors { fill: parent; margins: -5 }
            radius: 75
            color: "transparent"
            border { width: 2; color: Look.text }
            visible: o.activeFocus && o.Window.window && o.Window.window.byKeys
        }
        MouseArea {
            id: area
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: o.clicked()
        }
    }
}
