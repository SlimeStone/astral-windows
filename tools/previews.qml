// The pictures of themes in Astral Control: the Themes panel's miniature of
// the desktop, saved. tools/previews.py copies this into the shell's folder
// and runs it there.
import QtQuick
import QtQuick.Window
import Quickshell
import qs.modules.lockthemes

Window {
    id: win

    // style=file;style=file…
    readonly property var jobs: Quickshell.env("ASTRAL_PREVIEWS").split(";").map(j => j.split("="))
    property int at: -1

    width: 1200
    height: 800
    visible: true
    flags: Qt.FramelessWindowHint | Qt.WindowDoesNotAcceptFocus
    color: "black"

    DesktopThemesTab {
        id: tab
        width: 2400
        height: 750 + children[0].height + 20 // the miniature comes out 1200 x 750
    }

    // Brings the miniature, under the strip of cards, into the window.
    Binding {
        target: tab
        property: "y"
        value: -(tab.children[0].height + 20)
    }

    function next() {
        at++;
        if (at >= jobs.length) {
            Qt.quit();
            return;
        }
        tab.sel = tab.entries.findIndex(t => (t ? t.id : "") === jobs[at][0]);
        settle.restart();
    }

    Timer {
        id: settle
        interval: 1600
        onTriggered: tab.children[1].grabToImage(r => {
            console.log(win.jobs[win.at][0], r.saveToFile(win.jobs[win.at][1]) ? "saved" : "NOT saved");
            win.next();
        })
    }

    Timer {
        interval: 2500
        running: true
        onTriggered: win.next()
    }
}
