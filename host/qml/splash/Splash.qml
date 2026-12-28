import QtQuick

// astral.script (the Plymouth theme) on Windows: the same art, the same
// numbers. `mode` is boot, shutdown or reboot; `target` is how far along.
Rectangle {
    id: root

    property string mode: "boot"
    property real target: 0
    property bool complete: false // boot is over: finish the dial, then `landed`
    signal landed()

    readonly property bool leaving: mode === "shutdown" || mode === "reboot"
    readonly property real s: height / 1600
    readonly property real cx: width / 2
    readonly property real cy: leaving ? height / 2 : 472 * s
    readonly property real r: 251.2 * s
    readonly property real reach: width * 0.6

    property real sec: 0
    property real value: 0
    readonly property real fade: clamp((sec - 0.5) / 0.7)
    readonly property real spin: { const t = sec * 0.35; return t - Math.floor(t); }
    readonly property real smooth: (1 + Math.cos(spin * 2 * Math.PI)) / 2
    readonly property real remaining: 1 - ease((sec - 0.6) / 4)
    readonly property real arc: mode === "reboot" ? smooth : mode === "shutdown" ? remaining : value

    function clamp(v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
    function ease(v) { v = 1 - clamp(v); return 1 - v * v * v; }

    color: "#0e0707"

    FrameAnimation {
        running: root.visible
        onTriggered: {
            const step = Math.min(0.04, frameTime);
            root.sec += step;
            const to = root.complete ? 1 : root.target;
            root.value += (to - root.value) * root.clamp((root.complete ? 9 : 3.5) * step);
            if (to - root.value < 0.002)
                root.value = to;
            if (root.complete && root.value >= 1 && root.sec > 1.3)
                root.landed();
            for (let i = 0; i < stars.count; i++)
                stars.itemAt(i).advance(step);
        }
    }

    component Art: Image {
        property real px
        property real py
        width: implicitWidth * root.s
        height: implicitHeight * root.s
        x: px - width / 2
        y: py - height / 2
        smooth: true
        mipmap: true
        asynchronous: false
    }

    Image {
        anchors.centerIn: parent
        width: 2560 * Math.max(root.width / 2560, root.height / 1600)
        height: 1600 * Math.max(root.width / 2560, root.height / 1600)
        source: "bg.png"
    }

    Repeater {
        id: stars
        model: 56
        Art {
            required property int index
            property real angle: 0
            property real speed: 0
            property real t: Math.random()
            readonly property real k: root.leaving ? 1 - t : t
            readonly property real d: root.r * 1.15 + root.reach * k * k
            function seed() { angle = Math.random() * 2 * Math.PI; speed = 0.0022 + Math.random() * 0.0045; }
            function advance(step) {
                let n = t + speed * 50 * step;
                if (n >= 1) { n = 0; seed(); }
                t = n;
            }
            Component.onCompleted: seed()
            source: "star" + (index % 3) + ".png"
            px: root.cx + Math.cos(angle) * d
            py: root.cy + Math.sin(angle) * d
            opacity: root.clamp(root.leaving ? Math.min(k * 3, t * 6) : k * 3) * 0.85 * root.clamp(root.sec / 1.5)
        }
    }

    Art { source: "ring.png"; px: root.cx; py: root.cy; opacity: root.fade }

    Repeater {
        model: 120
        Image {
            required property int index
            readonly property real a: -Math.PI / 2 + (index + 0.5) * 2 * Math.PI / 120
            source: "seg" + index + ".png"
            width: implicitWidth * root.s
            height: implicitHeight * root.s
            x: root.cx + (Math.floor(300 + Math.cos(a) * 251.2) - 312) * root.s
            y: root.cy + (Math.floor(300 + Math.sin(a) * 251.2) - 312) * root.s
            opacity: root.clamp(root.arc * 120 - index) * root.fade
            visible: opacity > 0
        }
    }

    Art {
        source: "planet.png"
        readonly property real a: 2.2 + root.sec * 0.5
        px: root.cx + Math.cos(a) * (root.r - 38 * root.s)
        py: root.cy + Math.sin(a) * (root.r - 38 * root.s)
        opacity: root.fade
    }
    Art {
        visible: root.leaving
        source: "core.png"
        px: root.cx
        py: root.cy
        opacity: root.mode === "reboot" ? root.fade * (0.6 + 0.4 * Math.cos(root.sec * 4.4))
            : root.fade * (0.25 + 0.75 * root.remaining) * (0.85 + 0.15 * Math.cos(root.sec * 3))
    }
    Art {
        source: "comet.png"
        readonly property real a: -Math.PI / 2 + root.arc * 2 * Math.PI
        px: root.cx + Math.cos(a) * root.r
        py: root.cy + Math.sin(a) * root.r
        opacity: root.mode === "reboot" ? root.fade
            : root.mode === "shutdown" ? root.fade * (0.35 + 0.65 * root.remaining)
            : root.fade * (0.85 + 0.15 * Math.cos(root.sec * 5))
    }

    // Arrival: the boot menu's big dial tightens into this one.
    Repeater {
        model: 90
        Art {
            required property int index
            readonly property real k: root.ease(root.sec)
            readonly property real rr: 560 * root.s + (root.r - 560 * root.s) * k
            readonly property real a: index * 2 * Math.PI / 90 + (1 - k) * 1.2
            source: "dot.png"
            visible: root.sec <= 1.3
            px: root.cx + Math.cos(a) * rr
            py: root.height / 2 + (root.cy - root.height / 2) * k + Math.sin(a) * rr
            opacity: root.sec > 0.8 ? root.clamp((1.2 - root.sec) / 0.4) : 1
        }
    }

    Row {
        visible: !root.leaving
        x: root.cx - width / 2
        y: root.cy - height / 2
        Repeater {
            model: String(Math.floor(root.value * 100 + 0.5)).split("")
            Image {
                required property string modelData
                source: "d" + modelData + ".png"
                width: implicitWidth * root.s
                height: implicitHeight * root.s
                anchors.verticalCenter: parent.verticalCenter
                opacity: root.fade
            }
        }
        Image {
            source: "pct.png"
            width: implicitWidth * root.s
            height: implicitHeight * root.s
            anchors.verticalCenter: parent.verticalCenter
            opacity: root.fade * 0.6
        }
    }

    component Caption: Art {
        property bool on: true
        property real shown: on ? root.fade : 0
        Behavior on shown { SmoothedAnimation { velocity: -1; duration: 500 } }
        px: root.cx
        py: root.cy + 328 * root.s
        opacity: shown
    }
    Caption { visible: !root.leaving; source: "l_ignition.png"; on: root.value <= 0.4 }
    Caption { visible: !root.leaving; source: "l_ascent.png"; on: root.value > 0.4 && root.value <= 0.8 }
    Caption { visible: !root.leaving; source: "l_orbit.png"; on: root.value > 0.8 }
    Caption { visible: root.leaving; source: root.mode === "reboot" ? "t_reboot.png" : "t_off.png" }
    Caption { visible: root.leaving; source: root.mode === "reboot" ? "s_reboot.png" : "s_off.png"; py: root.cy + 390 * root.s }
}
