pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Shapes
import Quickshell
import qs.colors
import qs.modules.control
import qs.services as Services

// The launcher as a star map: the apps are planets on a tilted orbit round a
// sun, the one chosen swung to the front, with its name set large under it.
// The most used come first, so the app at the front as it opens is likely
// the one wanted.
//
// ←→ ↑↓ (or the scroll wheel) turn the system, Page Up/Down by several, Tab
// steps through the app's actions; typing leaves only the apps that match
// (AppRegistry.search), best at the front. Enter, or a click on the front
// planet, launches it; a click on another brings it round. LauncherStage has
// the rest. It moves only while it's open.
LauncherStage {
    id: root

    hints: "type to search    ← →  orbit    ↵  launch" + (actions.length > 0 ? "    ⇥  actions" : "") + "    esc  close"
    debounce: 70
    keyHandler: event => root.navKey(event)
    wheelHandler: wheel => root.scroll(wheel)

    // ── The apps ─────────────────────────────────────────────────────────────

    readonly property var results: {
        const reg = Services.AppRegistry;
        if (settledQuery.trim().length > 0)
            return reg.search(settledQuery).slice(0, 48);
        return reg.apps.slice().sort((a, b) => reg.usageWeight(b) - reg.usageWeight(a) || a.name.localeCompare(b.name));
    }
    readonly property int count: results.length
    // Degrees from one planet to the next; with enough of them they go all
    // the way round, and past a dozen the far side is where they come and go.
    readonly property real step: Math.max(30, Math.min(60, 360 / Math.max(1, count)))
    readonly property bool wraps: count >= 6

    property real position: 0
    property real target: 0
    readonly property int current: count > 0 ? wrap(Math.round(target)) : -1
    readonly property var app: current >= 0 && current < count ? results[current] : null
    readonly property var actions: app ? app.actions.slice(0, 4) : []
    // The action Tab is on, -1 for the app itself.
    property int actionIndex: -1
    onAppChanged: actionIndex = -1

    onResultsChanged: {
        turning.stop();
        target = 0;
        position = 0;
        settle.restart();
    }

    function wrap(i) {
        return count > 0 ? ((i % count) + count) % count : 0;
    }

    // Where planet `i` stands, in degrees round from the front (±180).
    function angleOf(i) {
        let d = i - position;
        if (wraps) {
            d = ((d % count) + count) % count;
            if (d > count / 2)
                d -= count;
        }
        return d * step;
    }

    function turnTo(to) {
        target = to;
        turning.from = position;
        turning.to = to;
        turning.restart();
    }

    function turnBy(n) {
        if (count === 0)
            return;
        let to = Math.round(target) + n;
        if (!wraps)
            to = Math.max(0, Math.min(count - 1, to));
        turnTo(to);
    }

    function turnToIndex(i) {
        let d = i - wrap(Math.round(target));
        if (wraps && Math.abs(d) > count / 2)
            d -= Math.sign(d) * count;
        turnTo(Math.round(target) + d);
    }

    function activate() {
        launch(app, actionIndex >= 0 ? actions[actionIndex] : null);
    }

    function navKey(event) {
        const n = actions.length;
        switch (event.key) {
        case Qt.Key_Return:
        case Qt.Key_Enter:
            activate();
            return true;
        case Qt.Key_Left:
        case Qt.Key_Up:
            turnBy(-1);
            return true;
        case Qt.Key_Right:
        case Qt.Key_Down:
            turnBy(1);
            return true;
        case Qt.Key_PageUp:
            turnBy(-5);
            return true;
        case Qt.Key_PageDown:
            turnBy(5);
            return true;
        case Qt.Key_Tab:
        case Qt.Key_Backtab:
            if (n > 0)
                actionIndex = (actionIndex + 1 + (event.key === Qt.Key_Tab ? 1 : -1) + n + 1) % (n + 1) - 1;
            return true;
        }
        return false;
    }

    property real _scrolled: 0
    function scroll(wheel) {
        const d = Math.abs(wheel.angleDelta.x) > Math.abs(wheel.angleDelta.y) ? wheel.angleDelta.x : wheel.angleDelta.y;
        _scrolled -= d / 120;
        const whole = _scrolled > 0 ? Math.floor(_scrolled) : Math.ceil(_scrolled);
        if (whole !== 0) {
            _scrolled -= whole;
            turnBy(whole);
        }
    }

    NumberAnimation {
        id: turning
        target: root
        property: "position"
        duration: 420
        easing.type: Easing.OutCubic
    }

    // New results drift in along the orbit (0 → 1).
    property real settled: 1
    NumberAnimation {
        id: settle
        target: root
        property: "settled"
        from: 0
        to: 1
        duration: 320
        easing.type: Easing.OutCubic
    }

    // ── The system's build ───────────────────────────────────────────────────

    readonly property real u: Math.max(0.6, Math.min(1.15, freeH / 1100))
    readonly property real cx: freeL + freeW / 2
    readonly property real sunY: freeT + freeH * 0.43
    readonly property real rx: Math.min(freeW * 0.34, 700 * u) * (0.55 + 0.45 * shown)
    readonly property real ry: rx * 0.27
    readonly property real spin: (1 - shown) * -110 + (1 - settled) * -22

    // ── Space ────────────────────────────────────────────────────────────────

    // The wallpaper's own sky, over whatever is open behind.
    Image {
        anchors.fill: parent
        opacity: root.shown * (status === Image.Ready ? 1 : 0)
        source: "file://" + Quickshell.env("HOME") + "/.cache/current_wallpaper"
        sourceSize: Qt.size(root.width, root.height)
        fillMode: Image.PreserveAspectCrop
        asynchronous: true
        cache: false
        Behavior on opacity {
            enabled: root.shown === 1
            NumberAnimation { duration: 200 }
        }
    }

    ShaderEffect {
        anchors.fill: parent
        opacity: root.shown

        property real itemWidth: width
        property real itemHeight: height
        property real starScale: 1
        property real veil: 0.66
        property real nebula: 0.9
        property real vignette: 0.8
        property color veilColor: Colors.surface_container_lowest
        property color tintA: root.accent
        property color tintB: root.accent2

        fragmentShader: Qt.resolvedUrl("../../shaders/desktop_stars.frag.qsb")
    }

    component Orbit: Shape {
        id: orbit
        property real k: 1
        property color ink: root.accent
        property real strength: 0.3
        property bool dashed: false
        anchors.fill: parent
        opacity: root.shown
        preferredRendererType: Shape.CurveRenderer
        ShapePath {
            fillColor: "transparent"
            strokeColor: Colors.withAlpha(orbit.ink, orbit.strength)
            strokeWidth: 1.2
            strokeStyle: orbit.dashed ? ShapePath.DashLine : ShapePath.SolidLine
            dashPattern: [2, 6]
            PathAngleArc {
                centerX: root.cx
                centerY: root.sunY
                radiusX: root.rx * orbit.k
                radiusY: root.ry * orbit.k
                startAngle: 0
                sweepAngle: 360
            }
        }
    }

    Orbit { k: 0.34; strength: 0.28; ink: root.accent2 }
    Orbit { k: 0.62; strength: 0.22; dashed: true }
    Orbit { k: 1; strength: 0.5 }
    Orbit { k: 1.24; strength: 0.14; dashed: true }

    Item {
        id: system
        anchors.fill: parent
        opacity: Math.min(1, root.shown * 1.4)

        // The sun: planets on the far side pass behind it.
        Canvas {
            id: sun
            z: 50
            width: 300 * root.u
            height: width
            x: root.cx - width / 2
            y: root.sunY - height / 2
            scale: 0.4 + 0.6 * root.shown

            readonly property color glow: root.accent
            onGlowChanged: requestPaint()
            onWidthChanged: requestPaint()
            onPaint: {
                const c = getContext("2d"), m = width / 2;
                c.reset();
                const g = c.createRadialGradient(m, m, 0, m, m, m);
                g.addColorStop(0, "white");
                g.addColorStop(0.13, "white");
                g.addColorStop(0.2, Colors.withAlpha(glow, 0.85));
                g.addColorStop(0.36, Colors.withAlpha(glow, 0.28));
                g.addColorStop(0.65, Colors.withAlpha(glow, 0.08));
                g.addColorStop(1, Colors.withAlpha(glow, 0));
                c.fillStyle = g;
                c.fillRect(0, 0, width, height);
            }

            SequentialAnimation on opacity {
                loops: Animation.Infinite
                NumberAnimation { to: 0.82; duration: 2400; easing.type: Easing.InOutSine }
                NumberAnimation { to: 1; duration: 2400; easing.type: Easing.InOutSine }
            }
        }

        // Two small moons on the inner orbits.
        component Moon: Rectangle {
            property real k
            property real a: 0
            property int period
            readonly property real rad: a * Math.PI / 180
            z: 50 + 10 * Math.cos(rad)
            width: (7 + 3 * Math.cos(rad)) * root.u
            height: width
            radius: width / 2
            x: root.cx + root.rx * k * Math.sin(rad) - width / 2
            y: root.sunY + root.ry * k * Math.cos(rad) - height / 2
            NumberAnimation on a {
                from: 0
                to: 360
                duration: period
                loops: Animation.Infinite
            }
        }
        Moon { k: 0.34; period: 9000; color: root.accent2 }
        Moon { k: 0.62; period: 21000; color: root.accent }

        // ── The planets ──────────────────────────────────────────────────────

        Repeater {
            model: root.results

            Item {
                id: planet
                required property var modelData
                required property int index

                readonly property real angle: root.angleOf(index)
                readonly property real rad: (angle + root.spin) * Math.PI / 180
                // 1 at the front of the orbit, 0 at the far side.
                readonly property real depth: (Math.cos(rad) + 1) / 2
                readonly property real near: Math.max(0, 1 - Math.abs(angle) / root.step)
                readonly property bool front: index === root.current
                readonly property bool leaving: root.launching && front
                readonly property bool hovered: mouse.containsMouse

                width: 128 * root.u
                height: width
                x: root.cx + root.rx * Math.sin(rad) - width / 2
                y: root.sunY + root.ry * Math.cos(rad) - height / 2
                z: depth * 100 + near
                scale: (0.4 + 0.42 * depth + 0.4 * near) * (hovered && !front ? 1.1 : 1)
                visible: opacity > 0.01
                opacity: (0.6 + 0.4 * depth) * root.settled * (root.count > 12 ? Math.max(0, Math.min(1, (172 - Math.abs(angle)) / 22)) : 1) * (root.launching && !front ? 0.3 : 1)

                // Lift-off
                transform: Translate {
                    y: planet.leaving ? -root.height * 0.75 : 0
                    Behavior on y {
                        NumberAnimation { duration: 480; easing.type: Easing.InCubic }
                    }
                }
                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.top: parent.verticalCenter
                    width: 10
                    height: planet.leaving ? 420 * root.u : 0
                    radius: 5
                    visible: planet.leaving
                    gradient: Gradient {
                        GradientStop { position: 0; color: root.accent }
                        GradientStop { position: 1; color: "transparent" }
                    }
                    Behavior on height {
                        NumberAnimation { duration: 260 }
                    }
                }

                // Atmosphere
                Rectangle {
                    anchors.centerIn: parent
                    width: parent.width * 1.22
                    height: width
                    radius: width / 2
                    color: Colors.withAlpha(root.accent, 0.10 + (planet.hovered ? 0.08 : 0))
                    opacity: Math.max(planet.near, planet.hovered ? 1 : 0)
                }
                Rectangle {
                    anchors.centerIn: parent
                    width: parent.width * 1.1
                    height: width
                    radius: width / 2
                    color: Colors.withAlpha(root.accent, 0.16)
                    opacity: planet.near
                }

                // The globe, lit from the sun's side
                Rectangle {
                    anchors.fill: parent
                    radius: width / 2
                    border.width: 1.5
                    border.color: Colors.withAlpha(root.accent, 0.35 + 0.6 * planet.near)
                    gradient: Gradient {
                        GradientStop { position: 0; color: Qt.tint(Colors.surface_container_highest, Colors.withAlpha(root.accent, 0.32)) }
                        GradientStop { position: 0.55; color: Colors.surface_container }
                        GradientStop { position: 1; color: Colors.surface_container_lowest }
                    }
                }

                Image {
                    anchors.centerIn: parent
                    width: parent.width * 0.54
                    height: width
                    source: Services.AppRegistry.iconForDesktopIcon(planet.modelData.icon)
                    sourceSize: Qt.size(192, 192)
                    asynchronous: true
                    fillMode: Image.PreserveAspectFit
                    smooth: true
                    mipmap: true
                }

                // Its name, while it isn't the one set large below.
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.top: parent.bottom
                    anchors.topMargin: 10
                    // much the same size however far off the planet is
                    transformOrigin: Item.Top
                    scale: (0.82 + 0.18 * planet.depth) / planet.scale
                    text: planet.modelData.name
                    width: Math.min(implicitWidth, 170)
                    elide: Text.ElideRight
                    font.family: root.bodyFont
                    font.pixelSize: 15 * root.u
                    color: root.light
                    opacity: (1 - planet.near) * (planet.hovered ? 1 : 0.8)
                }

                MouseArea {
                    id: mouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: planet.front ? root.activate() : root.turnToIndex(planet.index)
                    onWheel: wheel => root.scroll(wheel)
                }
            }
        }

        // Targeting ring round the front planet.
        Shape {
            id: reticle
            z: 99
            readonly property real r: 100 * root.u
            width: r * 2
            height: r * 2
            x: root.cx - r
            y: root.sunY + root.ry - r
            visible: root.app !== null && !root.launching
            opacity: root.shown * root.settled
            preferredRendererType: Shape.CurveRenderer

            component Arc: ShapePath {
                id: arc
                property real from
                fillColor: "transparent"
                strokeColor: Colors.withAlpha(root.accent2, 0.9)
                strokeWidth: 2
                capStyle: ShapePath.RoundCap
                PathAngleArc {
                    centerX: reticle.r
                    centerY: reticle.r
                    radiusX: reticle.r - 2
                    radiusY: reticle.r - 2
                    startAngle: arc.from
                    sweepAngle: 48
                }
            }
            Arc { from: 21 }
            Arc { from: 111 }
            Arc { from: 201 }
            Arc { from: 291 }

            RotationAnimation on rotation {
                from: 0
                to: 360
                duration: 24000
                loops: Animation.Infinite
            }
        }
    }

    // ── The search ───────────────────────────────────────────────────────────

    Rectangle {
        id: search
        width: Math.min(560 * root.u, root.freeW - 80)
        height: 58 * root.u
        x: root.cx - width / 2
        y: root.freeT + root.freeH * 0.085 - (1 - root.shown) * 30
        radius: height / 2
        opacity: root.shown
        color: Colors.withAlpha(Colors.surface_container_low, 0.82)
        border.width: 1.5
        border.color: Colors.withAlpha(root.count === 0 ? root.danger : root.accent, root.query.length > 0 ? 0.9 : 0.4)
        Behavior on border.color {
            ColorAnimation { duration: 160 }
        }

        // (a click here isn't a click on nothing)
        MouseArea {
            anchors.fill: parent
        }

        Text {
            id: lens
            anchors.left: parent.left
            anchors.leftMargin: 24 * root.u
            anchors.verticalCenter: parent.verticalCenter
            text: "✦"
            font.pixelSize: 20 * root.u
            color: root.accent
        }

        Item {
            anchors.left: lens.right
            anchors.leftMargin: 14 * root.u
            anchors.right: tally.left
            anchors.rightMargin: 14 * root.u
            height: parent.height
            clip: true

            Text {
                id: typed
                anchors.verticalCenter: parent.verticalCenter
                // a long search shows its end
                x: Math.min(0, parent.width - implicitWidth - 6)
                text: root.query
                textFormat: Text.PlainText
                font.family: root.bodyFont
                font.pixelSize: 21 * root.u
                color: root.light
            }
            Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                x: typed.x + typed.implicitWidth + 2
                width: 2
                height: 24 * root.u
                color: root.accent
                SequentialAnimation on opacity {
                    loops: Animation.Infinite
                    PauseAnimation { duration: 520 }
                    PropertyAction { value: 0 }
                    PauseAnimation { duration: 420 }
                    PropertyAction { value: 1 }
                }
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                x: 12
                visible: root.query.length === 0
                text: root.word("launcherSearch")
                font.family: root.bodyFont
                font.pixelSize: 21 * root.u
                color: Colors.withAlpha(root.light, 0.45)
            }
        }

        Text {
            id: tally
            anchors.right: parent.right
            anchors.rightMargin: 24 * root.u
            anchors.verticalCenter: parent.verticalCenter
            text: root.count > 0 ? (root.current + 1) + " / " + root.count : "0"
            font.family: root.monoFont
            font.pixelSize: 14 * root.u
            color: Colors.withAlpha(root.accent, 0.85)
        }
    }

    // ── Under the front planet ───────────────────────────────────────────────

    Column {
        id: info
        width: Math.min(900, root.freeW - 80)
        x: root.cx - width / 2
        y: root.sunY + root.ry + 118 * root.u + (1 - root.shown) * 40
        spacing: 10 * root.u
        opacity: root.launching ? 0 : root.shown
        Behavior on opacity {
            enabled: root.launching
            NumberAnimation { duration: 140 }
        }

        Text {
            width: parent.width
            height: 64 * root.u
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            text: root.app ? (root.upper ? root.app.name.toUpperCase() : root.app.name) : root.label(root.word("launcherEmpty"))
            fontSizeMode: Text.HorizontalFit
            minimumPixelSize: 22
            elide: Text.ElideRight
            font.family: root.displayFont
            font.pixelSize: (root.app ? 50 : 30) * root.u
            font.letterSpacing: root.upper ? 5 : 0
            color: root.app ? root.light : Colors.withAlpha(root.light, 0.65)
        }

        Text {
            width: parent.width
            visible: text.length > 0
            horizontalAlignment: Text.AlignHCenter
            text: root.app ? root.app.comment || root.app.genericName : ""
            elide: Text.ElideRight
            font.family: root.bodyFont
            font.pixelSize: 17 * root.u
            color: Colors.withAlpha(root.light, 0.75)
        }

        // The flight log
        Text {
            width: parent.width
            visible: root.app !== null
            horizontalAlignment: Text.AlignHCenter
            text: {
                if (!root.app)
                    return "";
                const n = Services.AppRegistry.launchCount(root.app);
                const parts = [n > 0 ? n + (n === 1 ? " launch" : " launches") : "Uncharted"];
                if (n > 0)
                    parts.push("last " + Qt.formatDate(new Date(Services.AppRegistry.lastLaunched(root.app)), "d MMM"));
                if (root.app.terminal)
                    parts.push("in " + Services.AppRegistry.terminal.replace(/^.*\//, ""));
                return root.label(parts.join("   ·   "));
            }
            font.family: root.uiFont
            font.pixelSize: 12 * root.u
            font.letterSpacing: root.labelSpacing
            font.capitalization: ControlStyle.caps
            color: Colors.withAlpha(root.accent2, 0.9)
        }

        Item {
            width: 1
            height: 4 * root.u
        }

        Row {
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: 10

            Repeater {
                model: root.actions

                Rectangle {
                    id: chip
                    required property var modelData
                    required property int index
                    readonly property bool chosen: root.actionIndex === index
                    width: chipText.implicitWidth + 30
                    height: 36 * root.u
                    radius: height / 2
                    color: chosen ? root.accent : Colors.withAlpha(root.accent, chipMouse.containsMouse ? 0.24 : 0.1)
                    border.width: 1
                    border.color: Colors.withAlpha(root.accent, chosen ? 1 : 0.4)

                    Text {
                        id: chipText
                        anchors.centerIn: parent
                        text: chip.modelData.name
                        font.family: root.bodyFont
                        font.pixelSize: 14 * root.u
                        color: chip.chosen ? Colors.on_primary : root.light
                    }

                    MouseArea {
                        id: chipMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: root.launch(root.app, chip.modelData)
                    }
                }
            }
        }
    }
}
