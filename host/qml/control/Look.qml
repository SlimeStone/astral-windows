pragma Singleton
import QtQuick

// The desktop's own colours, so this changes with the theme it applies (the
// backend fades them: a Behavior in a singleton crashes Qt 6.12).
QtObject {
    readonly property var c: Backend.colors
    readonly property color primary: c.primary ?? "#ff5449"
    readonly property color ink: c.on_primary ?? "#2b0002"
    readonly property color tertiary: c.tertiary ?? "#ffa45c"
    readonly property color error: c.error ?? "#ffb4ab"
    readonly property color text: c.on_surface ?? "#f6e7e4"
    readonly property color soft: c.on_surface_variant ?? "#dcc3bf"
    readonly property color line: c.outline_variant ?? "#6b4744"
    readonly property color lowest: c.surface_container_lowest ?? "#0e0707"
    readonly property color low: c.surface_container_low ?? "#1f1111"
    readonly property color container: c.surface_container ?? "#271616"
    readonly property color high: c.surface_container_high ?? "#321d1d"
    readonly property string font: "Adwaita Sans"
    readonly property string titleFont: "Orbitron"
    function a(col, alpha) { return Qt.rgba(col.r, col.g, col.b, alpha); }
}
