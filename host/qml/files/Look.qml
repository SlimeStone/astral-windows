pragma Singleton
import QtQuick

// ~/.config/gtk-4.0/astral-files.css, in QML.
QtObject {
    readonly property var c: Backend.colors
    readonly property color primary: c.primary ?? "#ff5449"
    readonly property color secondary: c.secondary ?? "#e8988c"
    readonly property color tertiary: c.tertiary ?? "#ffb787"
    readonly property color text: c.on_surface ?? "#f6e7e4"
    readonly property color lowest: c.surface_container_lowest ?? "#0f0606"
    readonly property color low: c.surface_container_low ?? "#201212"
    readonly property color container: c.surface_container ?? "#251616"
    readonly property string font: "Adwaita Sans"
    readonly property string titleFont: "Orbitron"
    readonly property int size: 14 // 10.5 pt
    function a(col, alpha) { return Qt.rgba(col.r, col.g, col.b, alpha); }
    function hex(col) { return Qt.rgba(col.r, col.g, col.b, 1).toString().slice(1); }
}
