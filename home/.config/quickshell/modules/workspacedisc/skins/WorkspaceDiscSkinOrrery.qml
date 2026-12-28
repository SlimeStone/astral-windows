import QtQuick
import qs.services
import qs.colors

// Orrery: the workspaces as planets on an orbit round a small sun, on a disc
// of night sky. The one you're on is lit; one with windows has a ring.
Item {
    id: root

    property int discRadius: 0
    property int effectiveN: 1

    readonly property real orbitRadius: Math.round(WorkspaceDiscService.chamberRadius * UIScale.value)
    readonly property color activeNumberColor: Colors.on_primary

    property Component chamberDelegate: Component {
        Item {
            id: planet
            property bool isActive: false
            property bool hasWindows: false

            // Glow
            Rectangle {
                anchors.centerIn: parent
                width: parent.width * 1.28
                height: width
                radius: width / 2
                color: Colors.withAlpha(Colors.primary, 0.22)
                opacity: planet.isActive ? 1 : 0
                Behavior on opacity { NumberAnimation { duration: Anim.fast } }
            }

            // Body, lit from the upper left
            Rectangle {
                anchors.centerIn: parent
                width: parent.width * 0.86
                height: width
                radius: width / 2
                rotation: -35
                gradient: Gradient {
                    GradientStop { position: 0; color: planet.isActive ? Colors.primary_fixed : Colors.surface_container_highest }
                    GradientStop { position: 1; color: planet.isActive ? Colors.primary : Colors.surface_container_low }
                }
                border.width: 1
                border.color: Colors.withAlpha(planet.isActive ? Colors.primary_fixed : Colors.primary, planet.isActive ? 0.9 : 0.25)
            }

            // Ring: it has windows
            Rectangle {
                anchors.centerIn: parent
                width: parent.width * 1.12
                height: width
                radius: width / 2
                color: "transparent"
                border.width: 1.5
                border.color: Colors.withAlpha(Colors.tertiary, 0.8)
                visible: planet.hasWindows && !planet.isActive
            }
        }
    }

    Rectangle {
        anchors.fill: parent
        anchors.margins: 1
        radius: width / 2
        color: Colors.withAlpha(Colors.surface_container_lowest, 0.86)
        border.width: 1
        border.color: Colors.withAlpha(Colors.primary, 0.35)
    }

    Canvas {
        anchors.fill: parent

        readonly property color _a: Colors.primary
        on_AChanged: requestPaint()
        readonly property color _b: Colors.tertiary
        on_BChanged: requestPaint()
        readonly property real _r: root.discRadius
        on_RChanged: requestPaint()
        readonly property real _orbit: root.orbitRadius
        on_OrbitChanged: requestPaint()

        onPaint: {
            const ctx = getContext("2d");
            ctx.reset();
            const c = _r;
            const ring = (r, col, a, dash) => {
                ctx.strokeStyle = Colors.withAlpha(col, a);
                ctx.lineWidth = 1;
                ctx.setLineDash(dash);
                ctx.beginPath();
                ctx.arc(c, c, r, 0, 2 * Math.PI);
                ctx.stroke();
            };
            ring(_orbit, _a, 0.45, []);
            ring(_orbit * 0.5, _b, 0.35, [2, 4]);
            // Graduated rim
            for (let i = 0; i < 72; i++) {
                const t = i * Math.PI / 36;
                const long = i % 6 === 0;
                ctx.setLineDash([]);
                ctx.strokeStyle = Colors.withAlpha(_a, long ? 0.6 : 0.25);
                ctx.beginPath();
                ctx.moveTo(c + Math.cos(t) * (_r - 3), c + Math.sin(t) * (_r - 3));
                ctx.lineTo(c + Math.cos(t) * (_r - (long ? 9 : 6)), c + Math.sin(t) * (_r - (long ? 9 : 6)));
                ctx.stroke();
            }
            // Sun
            const g = ctx.createRadialGradient(c, c, 0, c, c, _orbit * 0.42);
            g.addColorStop(0, "white");
            g.addColorStop(0.22, Colors.withAlpha(_a, 0.95));
            g.addColorStop(0.4, Colors.withAlpha(_a, 0.25));
            g.addColorStop(1, Colors.withAlpha(_a, 0));
            ctx.fillStyle = g;
            ctx.beginPath();
            ctx.arc(c, c, _orbit * 0.42, 0, 2 * Math.PI);
            ctx.fill();
        }
    }
}
