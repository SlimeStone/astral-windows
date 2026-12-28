import QtQuick

TextInput {
    color: Look.text
    selectionColor: Look.a(Look.primary, .5)
    selectedTextColor: Look.text
    selectByMouse: true
    clip: true
    verticalAlignment: TextInput.AlignVCenter
    font.family: Look.font
    font.pixelSize: Look.size
    cursorDelegate: Rectangle {
        width: 1.5
        color: Look.primary
        visible: parent.activeFocus
        SequentialAnimation on opacity { loops: Animation.Infinite; running: true; PauseAnimation { duration: 600 } PropertyAction { value: 0 } PauseAnimation { duration: 600 } PropertyAction { value: 1 } }
    }
}
