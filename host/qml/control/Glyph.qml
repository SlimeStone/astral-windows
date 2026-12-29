import QtQuick

// A Material symbol, by name.
Text {
    property int size: 20
    property bool filled: false
    font.family: "Material Symbols Rounded"
    font.pixelSize: size
    font.variableAxes: ({ FILL: filled ? 1 : 0, wght: 400, opsz: 24 })
    color: Look.text
    horizontalAlignment: Text.AlignHCenter
    verticalAlignment: Text.AlignVCenter
    Accessible.ignored: true
}
