pragma ComponentBehavior: Bound
import QtQuick
import qs.colors
import qs.modules.lock

// Astral desktop theme, over the wallpaper: a still starfield and nebula in
// the wallpaper's colours. Static once drawn: the sky fades in as it switches
// on. See ThemeLayer.
Item {
    id: root

    property real boot: 1
    property date now: new Date()
    property real pxScale: 1

    readonly property color accent: Colors.primary
    readonly property color accent2: Colors.tertiary

    ShaderEffect {
        anchors.fill: parent
        opacity: root.boot

        property real itemWidth: width
        property real itemHeight: height
        property real starScale: Math.min(1.6, 1 / root.pxScale)
        property real veil: 0.16
        property real nebula: 1
        property real vignette: 0.4
        property color veilColor: Colors.background
        property color tintA: root.accent
        property color tintB: root.accent2

        fragmentShader: Qt.resolvedUrl("../../shaders/desktop_stars.frag.qsb")
    }

    // Now and then a shooting star, for under a second. Nothing is drawn or
    // animated in between, and never in the small previews.
    Timer {
        interval: 20000
        running: root.visible && root.pxScale === 1
        repeat: true
        onTriggered: {
            interval = 25000 + Math.random() * 45000;
            meteor.fromX = root.width * (0.25 + Math.random() * 0.65);
            meteor.fromY = root.height * (0.08 + Math.random() * 0.3);
            meteor.angle = 148 + Math.random() * 16;
            meteor.reach = root.width * (0.16 + Math.random() * 0.14);
            fall.restart();
        }
    }

    Item {
        id: meteor

        property real fromX: 0
        property real fromY: 0
        property real angle: 155
        property real reach: 400
        property real t: 0
        readonly property real rad: angle * Math.PI / 180

        visible: fall.running
        x: fromX + Math.cos(rad) * reach * t
        y: fromY + Math.sin(rad) * reach * t
        rotation: angle
        opacity: Math.sin(Math.PI * t)

        Rectangle {
            x: -width
            y: -1
            width: 170 * Math.min(1, meteor.t * 2.5)
            height: 2
            radius: 1
            gradient: Gradient {
                orientation: Gradient.Horizontal
                GradientStop { position: 0; color: "transparent" }
                GradientStop { position: 0.7; color: Qt.alpha(root.accent, 0.5) }
                GradientStop { position: 1; color: "white" }
            }
        }

        Rectangle {
            x: -5
            y: -5
            width: 10
            height: 10
            radius: 5
            color: Qt.alpha(root.accent, 0.35)
        }

        NumberAnimation {
            id: fall
            target: meteor
            property: "t"
            from: 0
            to: 1
            duration: 850
            easing.type: Easing.InOutSine
        }
    }
}
