pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Window
import QtQuick.Effects
import "."

Window {
    id: win
    width: Math.min(1120, Screen.desktopAvailableWidth - 40)
    height: Math.min(740, Screen.desktopAvailableHeight - 60)
    minimumWidth: 640
    minimumHeight: 460
    visible: true
    title: "Astral Control"
    color: Look.lowest

    property bool byKeys: false // focus rings only for who uses the keyboard
    readonly property string now: Backend.state
    readonly property var all: Backend.themes.concat(Backend.broken)
    property string pick: Backend.current || (all[0]?.id ?? "")
    readonly property var theme: Backend.themes.find(t => t.id === pick) ?? Backend.themes[0] ?? null
    readonly property bool inUse: !!theme && theme.id === Backend.current

    Component.onCompleted: Backend.dress(win)
    Connections {
        target: Backend
        function onSaid(text, bad) { note.say(text, bad); }
        function onAdded(id) { win.pick = id; }
    }

    // Drawn for 940 x 640 or more; smaller than that, everything shrinks.
    Item {
        id: page
        readonly property real fit: Math.min(1, win.width / 940, win.height / 640)
        width: win.width / fit
        height: win.height / fit
        scale: fit
        transformOrigin: Item.TopLeft
        focus: true
        Keys.onPressed: e => { if (e.key === Qt.Key_Tab || e.key === Qt.Key_Backtab) win.byKeys = true; }

        // ── On and off ───────────────────────────────────────────────────────
        Item {
            id: left
            width: 324
            height: parent.height

            Repeater { // a few stars
                model: 46
                Rectangle {
                    required property int index
                    readonly property real r: (Math.sin(index * 127.1) * 43758.5453) % 1
                    readonly property real s: (Math.sin(index * 311.7) * 24634.6345) % 1
                    x: Math.abs(r) * left.width
                    y: Math.abs(s) * left.height
                    width: index % 9 === 0 ? 2 : 1; height: width; radius: 1
                    color: index % 5 === 0 ? Look.tertiary : Look.text
                    opacity: (.12 + .3 * Math.abs(r * s)) * (.5 + .5 * orbit.lit)
                }
            }

            Text {
                x: 28; y: 24
                text: "ASTRAL"
                color: Look.text
                font { family: Look.titleFont; pixelSize: 17; weight: Font.Bold; letterSpacing: 5 }
            }

            Orbit {
                id: orbit
                anchors.horizontalCenter: parent.horizontalCenter
                y: 62 + Math.max(0, (left.height - 700) / 5)
                state_: win.now
                alive: win.active
                enabled: Backend.installed && !busy && win.now !== "stuck"
                focus: true
                onClicked: if (on) Backend.turnOff(); else Backend.turnOn()
            }

            Column {
                id: words
                anchors { top: orbit.bottom; topMargin: 14; left: parent.left; right: parent.right; margins: 28 }
                spacing: 6
                Text {
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    text: !Backend.installed ? "Astral isn't installed" : ({ off: "Astral is off", starting: "Turning on…", on: "Astral is on", stopping: "Giving Windows back…", stuck: "Astral doesn't answer" })[win.now]
                    color: Look.text
                    font { family: Look.font; pixelSize: 22; weight: Font.DemiBold }
                }
                Text {
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    lineHeight: 1.2
                    text: !Backend.installed ? "Run install.cmd first." : ({
                        off: "Windows looks as it always does. Turning Astral on tiles your open windows.",
                        starting: "The desktop is loading.",
                        on: "Super+M turns it off too.",
                        stopping: "The taskbar and your windows are coming back.",
                        stuck: "You can end it here. Windows' own look comes back."
                    })[win.now]
                    color: Look.a(Look.soft, .85)
                    font { family: Look.font; pixelSize: 13 }
                }
                Item {
                    visible: win.now === "stuck"
                    width: parent.width; height: 48
                    Action { anchors.centerIn: parent; main: true; text: "End Astral"; onClicked: Backend.forceOff() }
                }
            }

            Column {
                anchors { left: parent.left; right: parent.right; bottom: parent.bottom; leftMargin: 28; rightMargin: 28; bottomMargin: 18 }
                Toggle { width: parent.width; title: "Start with Windows"; note: "On as soon as you sign in"; on: !!Backend.options.autostart; onToggled: v => Backend.setOption("autostart", v) }
                Toggle { width: parent.width; title: "Hide the Windows taskbar"; note: win.now === "on" ? "From the next time it's on" : "Astral has its own bar"; on: !!Backend.options.hideWindowsUi; onToggled: v => Backend.setOption("hideWindowsUi", v) }
                Toggle { width: parent.width; title: "Restyle Windows too"; note: win.now === "on" ? "From the next time it's on" : "Its colours, pointer and background"; on: !!Backend.options.windowsTheme; onToggled: v => Backend.setOption("windowsTheme", v) }
                Toggle { width: parent.width; title: "Keep my wallpaper"; note: "Themes take their colours from it"; on: !!Backend.options.keepWallpaper; onToggled: v => Backend.setOption("keepWallpaper", v) }
            }
        }

        // ── Themes ───────────────────────────────────────────────────────────
        Item {
            id: right
            anchors { left: left.right; right: parent.right; top: parent.top; bottom: parent.bottom; rightMargin: 24; topMargin: 20 }

            Item {
                id: hero
                width: parent.width
                height: Math.round(Math.min(width * .56, page.height * .5))

                Item {
                    id: stage
                    anchors.fill: parent
                    layer.enabled: true
                    layer.effect: MultiEffect { maskEnabled: true; maskSource: heroMask; maskThresholdMin: .5; maskSpreadAtMin: 1 }

                    property string shown: win.theme?.preview ?? ""
                    property bool second: false
                    onShownChanged: { const to = second ? a : b; to.source = shown; second = !second; }

                    Rectangle { anchors.fill: parent; color: Look.container }
                    component Picture: Image {
                        anchors.fill: parent
                        fillMode: Image.PreserveAspectCrop
                        verticalAlignment: Image.AlignTop
                        asynchronous: true
                        scale: 1.012
                        mipmap: true
                        Behavior on opacity { NumberAnimation { duration: 380; easing.type: Easing.InOutQuad } }
                    }
                    Picture { id: a; opacity: stage.second && b.status === Image.Ready ? 0 : 1 }
                    Picture { id: b; opacity: stage.second && status === Image.Ready ? 1 : 0 }

                    Rectangle {
                        anchors.fill: parent
                        gradient: Gradient {
                            GradientStop { position: 0; color: Look.a(Look.lowest, 0) }
                            GradientStop { position: .35; color: Look.a(Look.lowest, .1) }
                            GradientStop { position: .72; color: Look.a(Look.lowest, .82) }
                            GradientStop { position: 1; color: Look.a(Look.lowest, .97) }
                        }
                    }
                }
                Rectangle { id: heroMask; anchors.fill: parent; radius: 22; visible: false; layer.enabled: true }
                Rectangle { anchors.fill: parent; radius: 22; color: "transparent"; border { width: 1; color: Look.a(Look.text, .1) } }

                Column {
                    anchors { left: parent.left; right: buttons.left; bottom: parent.bottom; leftMargin: 26; rightMargin: 24; bottomMargin: 22 }
                    spacing: 5
                    Text {
                        width: parent.width
                        text: win.theme?.name ?? "No themes"
                        elide: Text.ElideRight
                        color: Look.text
                        font { family: win.theme?.font || Look.titleFont; pixelSize: 36 }
                    }
                    Text {
                        width: parent.width
                        text: (win.theme?.tagline ?? "") + (win.theme?.mine && win.theme.author ? "  ·  by " + win.theme.author : "")
                        elide: Text.ElideRight
                        color: win.theme?.accent || Look.primary
                        font { family: Look.font; pixelSize: 14; weight: Font.DemiBold }
                    }
                    Text {
                        width: Math.min(parent.width, 560)
                        text: win.theme?.description ?? ""
                        wrapMode: Text.WordWrap
                        maximumLineCount: 3
                        elide: Text.ElideRight
                        lineHeight: 1.2
                        color: Look.soft
                        font { family: Look.font; pixelSize: 13 }
                    }
                }
                Row {
                    id: buttons
                    anchors { right: parent.right; bottom: parent.bottom; margins: 22 }
                    spacing: 10
                    Action { visible: !!win.theme?.mine; icon: "delete"; hint: "Remove this theme"; onClicked: Backend.removeTheme(win.theme.id) }
                    Action {
                        visible: !!win.theme
                        main: !win.inUse
                        busy: !!Backend.applying
                        enabled: Backend.installed && !Backend.applying
                        icon: win.inUse ? "check" : ""
                        text: Backend.applying ? "Applying…" : !win.inUse ? "Use this theme" : win.now === "on" ? "In use" : "Selected"
                        onClicked: if (win.theme) Backend.apply(win.theme.id)
                    }
                }
            }

            Item {
                id: heading
                anchors { top: hero.bottom; topMargin: 14 }
                width: parent.width
                height: 40
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: "Themes"
                    color: Look.text
                    font { family: Look.font; pixelSize: 18; weight: Font.DemiBold }
                    Text { anchors { left: parent.right; leftMargin: 9; baseline: parent.baseline } text: Backend.themes.length; color: Look.a(Look.soft, .7); font { family: Look.font; pixelSize: 14 } }
                }
                Row {
                    anchors { right: parent.right; verticalCenter: parent.verticalCenter }
                    spacing: 8
                    Action { height: 34; icon: "folder_open"; text: "Themes folder"; onClicked: Backend.openThemesFolder() }
                    Action { height: 34; icon: "add"; text: "Add a theme"; onClicked: Qt.callLater(Backend.chooseTheme) }
                }
            }

            GridView {
                id: grid
                anchors { top: heading.bottom; topMargin: 6; left: parent.left; right: parent.right; bottom: parent.bottom; leftMargin: -8; rightMargin: -8 }
                readonly property int columns: Math.max(3, Math.floor(width / 178))
                cellWidth: Math.floor(width / columns)
                cellHeight: Math.round((cellWidth - 16) * 10 / 16) + 46
                topMargin: 6
                bottomMargin: 10
                clip: true
                model: win.all
                activeFocusOnTab: true
                boundsBehavior: Flickable.StopAtBounds
                keyNavigationEnabled: true
                currentIndex: win.all.findIndex(t => t.id === win.pick)
                Accessible.role: Accessible.List
                Accessible.name: "Themes"
                function step(by) { const i = currentIndex + by; if (i >= 0 && i < Backend.themes.length) { win.pick = win.all[i].id; positionViewAtIndex(i, GridView.Contain); } }
                Keys.onPressed: e => {
                    const by = { [Qt.Key_Left]: -1, [Qt.Key_Right]: 1, [Qt.Key_Up]: -columns, [Qt.Key_Down]: columns }[e.key];
                    if (by) { win.byKeys = true; step(by); e.accepted = true; }
                    else if (e.key === Qt.Key_Return || e.key === Qt.Key_Enter || e.key === Qt.Key_Space) { if (win.theme) Backend.apply(win.theme.id); e.accepted = true; }
                }
                delegate: Item {
                    id: cell
                    required property var modelData
                    width: grid.cellWidth
                    height: grid.cellHeight
                    ThemeCard {
                        anchors { fill: parent; leftMargin: 8; rightMargin: 8; topMargin: 4 }
                        theme: cell.modelData
                        chosen: !!cell.modelData.id && cell.modelData.id === win.theme?.id
                        inUse: !!cell.modelData.id && cell.modelData.id === Backend.current
                        keyed: grid.activeFocus && win.byKeys
                        onClicked: { win.byKeys = false; if (broken) note.say("“" + theme.name + "” can't be used. " + theme.error, true); else win.pick = theme.id; }
                        onUsed: if (!broken) Backend.apply(theme.id)
                    }
                }
            }
            Rectangle { // the scroll bar
                readonly property real room: grid.contentHeight + grid.topMargin + grid.bottomMargin
                visible: room > grid.height + 1
                x: parent.width + 8
                y: grid.y + (grid.contentY - grid.originY + grid.topMargin) / room * grid.height
                width: 6; radius: 3
                height: Math.max(30, grid.height * grid.height / room)
                color: Look.a(Look.text, slide.pressed ? .5 : slide.containsMouse ? .35 : .18)
                Behavior on color { ColorAnimation { duration: 140 } }
                MouseArea {
                    id: slide
                    anchors { fill: parent; leftMargin: -6; rightMargin: -6 }
                    hoverEnabled: true
                    preventStealing: true
                    property real from
                    onPressed: m => from = m.y
                    onPositionChanged: m => { if (pressed) grid.contentY = Math.max(grid.originY - grid.topMargin, Math.min(grid.originY - grid.topMargin + parent.room - grid.height, grid.contentY + (m.y - from) / grid.height * parent.room)); }
                }
            }
            Rectangle { // the row that's cut off fades out
                anchors { left: grid.left; right: grid.right; bottom: grid.bottom; rightMargin: 12 }
                height: 34
                visible: !grid.atYEnd
                gradient: Gradient { GradientStop { position: 0; color: Look.a(Look.lowest, 0) } GradientStop { position: 1; color: Look.lowest } }
            }
        }
    }

    // ── Dropping a theme in ──────────────────────────────────────────────────
    DropArea {
        id: drop
        anchors.fill: parent
        keys: ["text/uri-list"]
        onDropped: d => { Backend.addThemes(d.urls); d.accept(Qt.CopyAction); }
        Rectangle {
            anchors.fill: parent
            color: Look.a(Look.lowest, .86)
            opacity: drop.containsDrag ? 1 : 0
            visible: opacity > 0
            Behavior on opacity { NumberAnimation { duration: 160 } }
            Rectangle { anchors { fill: parent; margins: 26 } radius: 26; color: Look.a(Look.primary, .08); border { width: 2; color: Look.primary } }
            Column {
                anchors.centerIn: parent
                spacing: 10
                Glyph { anchors.horizontalCenter: parent.horizontalCenter; text: "palette"; size: 52; color: Look.primary }
                Text { text: "Drop to add the theme"; color: Look.text; font { family: Look.font; pixelSize: 20; weight: Font.DemiBold } }
            }
        }
    }

    // ── What happened ────────────────────────────────────────────────────────
    Rectangle {
        id: note
        property bool bad: false
        function say(text, isBad) { words2.text = text; bad = isBad; shown = true; away.interval = Math.max(4000, text.length * 75); away.restart(); }
        property bool shown: false
        anchors.horizontalCenter: parent.horizontalCenter
        y: shown ? win.height - height - 24 : win.height + 10
        width: Math.min(win.width - 60, words2.implicitWidth + 74)
        height: words2.height + 26
        radius: Math.min(22, height / 2)
        color: Look.high
        border { width: 1; color: bad ? Look.a(Look.error, .6) : Look.a(Look.text, .15) }
        visible: y < win.height
        Behavior on y { NumberAnimation { duration: 280; easing.type: Easing.OutCubic } }
        Accessible.role: Accessible.AlertMessage
        Accessible.name: words2.text
        Glyph { x: 18; anchors.verticalCenter: parent.verticalCenter; text: note.bad ? "error" : "check_circle"; color: note.bad ? Look.error : Look.primary }
        Text {
            id: words2
            x: 48
            anchors.verticalCenter: parent.verticalCenter
            width: Math.min(implicitWidth, win.width - 60 - 74)
            wrapMode: Text.WordWrap
            color: Look.text
            font { family: Look.font; pixelSize: 14 }
        }
        Timer { id: away; onTriggered: note.shown = false }
        MouseArea { anchors.fill: parent; onClicked: note.shown = false }
    }
}
