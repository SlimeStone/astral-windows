pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Window
import Astral.Files
import "."

Window {
    id: win
    width: Backend.setting("width", 890)
    height: Backend.setting("height", 550)
    minimumWidth: 420
    minimumHeight: 294
    visible: true
    title: tab.path ? Backend.titleOf(tab.path) : "Files"
    color: Look.lowest

    property alias overlay: overlayItem
    readonly property int side: width < 620 ? 0 : Math.max(180, Math.min(280, Math.round(width * .2)))
    readonly property var sizes: [48, 64, 96, 168, 256]
    property int zoom: Backend.setting("zoom", 3) // "large"
    property bool list: Backend.setting("list", false)
    property bool searching: false
    property bool typing: false // the path
    readonly property bool inTrash: tab.path === "trash:"
    readonly property bool virtual: tab.path.endsWith(":")

    // ── Tabs, each with where it has been ──────────────────────────────
    property var tabs: Backend.folders.map(p => ({ path: p, back: [], forward: [], y: 0 }))
    property int current: 0
    readonly property var tab: tabs[current] ?? ({ path: "", back: [], forward: [], y: 0 })
    property string land: "" // to select once its folder is listed

    function change(t) { const l = tabs.slice(); l[current] = t; tabs = l; }
    function show(path, select) {
        land = select ?? "";
        searching = false; search.text = ""; typing = false;
        model.path = path;
        sel = ({}); cursor = -1; anchor = -1;
        view.contentY = view.originY;
    }
    function go(path, select) {
        if (path === "network:") { Backend.open(path); return; }
        if (path === tab.path && !model.query) { if (select) land = select; return; }
        if (path !== tab.path) change({ path: path, back: tab.back.concat([tab.path]), forward: [], y: 0 });
        show(path, select);
    }
    function back() { if (!tab.back.length) return; const b = tab.back.slice(), to = b.pop(), from = tab.path; change({ path: to, back: b, forward: tab.forward.concat([from]), y: 0 }); show(to, from); }
    function forward() { if (!tab.forward.length) return; const f = tab.forward.slice(), to = f.pop(); change({ path: to, back: tab.back.concat([tab.path]), forward: f, y: 0 }); show(to); }
    function up() { if (virtual) return; const c = Backend.crumbs(tab.path); if (c.length > 1) go(c[c.length - 2].path, tab.path); else { const p = Backend.resolve("..", tab.path); if (p && p !== tab.path) go(p, tab.path); } }
    function newTab(path) { tabs = tabs.concat([{ path: path, back: [], forward: [], y: 0 }]); pick(tabs.length - 1); }
    function pick(i) { current = i; show(tab.path); }
    function closeTab(i) {
        if (tabs.length < 2) { win.close(); return; }
        const l = tabs.slice(); l.splice(i, 1);
        const now = current > i || current >= l.length ? current - 1 : current;
        current = Math.max(0, now); tabs = l; show(tab.path);
    }

    // ── What's selected ────────────────────────────────────────────────
    property var sel: ({}) // by path
    property int cursor: -1
    property int anchor: -1
    readonly property var chosen: Object.keys(sel)
    function only(i) { const f = model.get(i); sel = f.path ? { [f.path]: true } : {}; cursor = i; anchor = i; }
    function toggle(i) { const s = Object.assign({}, sel), p = model.get(i).path; if (s[p]) delete s[p]; else s[p] = true; sel = s; cursor = i; anchor = i; }
    function range(i, keep) { const s = keep ? Object.assign({}, sel) : {}; const a = anchor < 0 ? 0 : anchor; for (let k = Math.min(a, i); k <= Math.max(a, i); k++) s[model.get(k).path] = true; sel = s; cursor = i; }
    function all() { const s = {}; for (let i = 0; i < model.count; i++) s[model.get(i).path] = true; sel = s; }
    function files() { return chosen.map(p => model.get(model.indexOf(p))).filter(f => f.path); }
    function focusFiles() { keys.forceActiveFocus(); }
    function reveal(i) { if (i >= 0) view.positionViewAtIndex(Math.floor(i / view.cols), ListView.Contain); }

    FileModel {
        id: model
        hidden: Backend.setting("hidden", false)
        sort: Backend.setting("sort", "name")
        descending: Backend.setting("descending", false)
        onListed: {
            const s = {};
            for (const p of Object.keys(win.sel)) if (indexOf(p) >= 0) s[p] = true;
            win.sel = s;
            if (win.land) { const i = indexOf(win.land); if (i >= 0) { win.only(i); win.reveal(i); win.land = ""; } }
        }
    }
    function setHidden(h) { model.hidden = h; Backend.remember("hidden", h); }
    function setSort(by, down) { model.sort = by; model.descending = down; Backend.remember("sort", by); Backend.remember("descending", down); }
    function setList(l) { list = l; Backend.remember("list", l); }
    function setZoom(z) { zoom = Math.max(0, Math.min(sizes.length - 1, z)); Backend.remember("zoom", zoom); }
    Component.onCompleted: { show(tab.path); focusFiles(); }
    onClosing: { Backend.remember("width", width); Backend.remember("height", height); }
    Connections { target: Backend; function onFailed(what) { note.say(what); } }

    // ── What can be done with them ─────────────────────────────────────
    function open(f) {
        if (!f || !f.path) return;
        if (inTrash) { note.say("Restore it to open it."); return; }
        if (f.isDir) go(f.path); else Backend.open(f.path);
    }
    function openChosen() { const l = files(); if (l.length === 1) open(l[0]); else for (const f of l) if (f.isDir) newTab(f.path); else Backend.open(f.path); }
    function rename() {
        const l = files();
        if (l.length !== 1 || inTrash) return;
        const f = l[0], full = f.path.slice(f.path.lastIndexOf("/") + 1);
        ask.ask({ title: f.isDir ? "Rename Folder" : "Rename File", yes: "Rename", name: full, stem: !f.isDir, act: n => { const p = Backend.rename(f.path, n); if (!p) win.land = f.path.slice(0, f.path.lastIndexOf("/") + 1) + n; return p; } });
    }
    function make(folder) {
        if (virtual) return;
        ask.ask({ title: folder ? "New Folder" : "New Document", yes: "Create", name: folder ? "" : "Untitled.txt", stem: true, act: n => { const p = Backend.create(tab.path, n, folder); if (!p) win.land = (tab.path.endsWith("/") ? tab.path : tab.path + "/") + n; return p; } });
    }
    function squeeze() {
        const l = files();
        if (!l.length || virtual) return;
        ask.ask({ title: "Compress", yes: "Create", name: (l.length === 1 ? l[0].name.replace(/\.[^.]+$/, "") : "Archive") + ".zip", stem: true, act: n => Backend.compress(l.map(f => f.path), /\.(zip|7z|tar|tgz|tar\.\w+)$/i.test(n) ? n : n + ".zip") });
    }
    function trash(forGood) {
        const l = chosen;
        if (!l.length) return;
        if (!forGood && !inTrash) { Backend.trash(l); return; }
        ask.ask({ title: "Permanently Delete?", body: (l.length === 1 ? "“" + files()[0].name + "”" : l.length + " items") + " can't be brought back.", yes: "Delete", danger: true, act: () => { Backend.remove(l); } });
    }
    function clean() { ask.ask({ title: "Empty Trash?", body: "Everything in the trash will be gone for good.", yes: "Empty Trash", danger: true, act: () => { Backend.emptyTrash(); } }); }
    function toggleSearch() { searching = !searching; if (searching) search.forceActiveFocus(); else { search.text = ""; model.query = ""; focusFiles(); } }
    function editPath() { typing = true; pathField.text = virtual ? "" : tab.path; pathField.forceActiveFocus(); pathField.selectAll(); }

    function fileMenu(x, y) {
        const l = files(), one = l.length === 1 ? l[0] : null, paths = l.map(f => f.path);
        if (inTrash) {
            menu.open([{ text: "Restore From Trash", run: () => Backend.restore(paths) }, null, { text: "Delete Permanently…", key: "Delete", run: () => trash(true) }], x, y);
            return;
        }
        const m = [{ text: "Open", key: "Return", run: openChosen }];
        if (one && one.isDir) m.push({ text: "Open in New Tab", key: "Ctrl+Return", run: () => newTab(one.path) }, { text: "Open in New Window", key: "Shift+Return", run: () => Backend.newWindow(one.path) }, { text: "Open in Terminal", run: () => Backend.terminal(one.path) });
        else if (one) m.push({ text: "Open With…", run: () => Backend.openWith(one.path) });
        if (one && (virtual || model.query)) m.push({ text: "Open Item Location", run: () => go(one.path.slice(0, one.path.lastIndexOf("/")) || "/", one.path) });
        m.push(null, { text: "Cut", key: "Ctrl+X", run: () => Backend.copy(paths, true) }, { text: "Copy", key: "Ctrl+C", run: () => Backend.copy(paths, false) }, { text: "Move to…", run: () => Backend.send(paths, true) }, { text: "Copy to…", run: () => Backend.send(paths, false) }, null);
        if (one) m.push({ text: "Rename…", key: "F2", run: rename });
        if (one && /\.(zip|7z|rar|tar|tgz|gz|xz|bz2|zst|iso|cab)$/i.test(one.path)) m.push({ text: "Extract", run: () => Backend.extract(one.path) });
        m.push({ text: "Compress…", on: !virtual, run: squeeze }, { text: "Move to Trash", key: "Delete", run: () => trash(false) }, null);
        const starred = l.every(f => f.starred);
        m.push({ text: starred ? "Unstar" : "Star", run: () => Backend.star(paths, !starred) });
        if (one) m.push({ text: "Properties", key: "Alt+Return", run: () => Backend.properties(one.path) });
        menu.open(m, x, y);
    }
    function folderMenu(x, y, centred) {
        if (inTrash) { menu.open([{ text: "Empty Trash…", on: model.count > 0, run: clean }, null, { text: "Select All", key: "Ctrl+A", run: all }], x, y); return; }
        menu.open([
            { text: "New Folder…", key: "Shift+Ctrl+N", on: !virtual, run: () => make(true) }, { text: "New Document…", on: !virtual, run: () => make(false) }, { text: "Open in Terminal", on: !virtual, run: () => Backend.terminal(tab.path) }, null,
            { text: "Paste", key: "Ctrl+V", on: !virtual && Backend.canPaste, run: () => Backend.paste(tab.path) }, { text: "Select All", key: "Ctrl+A", on: model.count > 0, run: all }, null,
            { text: "Properties", on: !virtual, run: () => Backend.properties(tab.path) }], x, y, centred);
    }
    function mainMenu(x, y) {
        menu.open([
            { text: "New Window", key: "Ctrl+N", run: () => Backend.newWindow(virtual ? Backend.home : tab.path) }, { text: "New Tab", key: "Ctrl+T", run: () => newTab(tab.path) }, null,
            { text: "Show Hidden Files", key: model.hidden ? undefined : "Ctrl+H", checked: model.hidden, run: () => setHidden(!model.hidden) }, null,
            { text: "Keyboard Shortcuts", key: "Ctrl+?", run: shortcuts }, { text: "About Files", run: about }], x, y, true);
    }
    function about() { ask.ask({ title: "Files", body: "The file manager of the Astral desktop, after GNOME's Files in its Astral dress.", yes: "Close", act: () => {} }); }
    function shortcuts() { ask.ask({ title: "Keyboard Shortcuts", yes: "Close", body: "Ctrl+F or just type: search\nCtrl+L: type a location\nAlt+←  Alt+→  Alt+↑: back, forward, up\nCtrl+T  Ctrl+W  Ctrl+Tab: tabs\nCtrl+1  Ctrl+2: list, grid\nCtrl++  Ctrl+−: icon size\nCtrl+H: hidden files\nF2: rename   F5: reload\nShift+Delete: delete for good", act: () => {} }); }
    function viewMenu(x, y) {
        const by = (text, s, d) => ({ text: text, checked: model.sort === s && model.descending === d, run: () => setSort(s, d) });
        menu.open([{ text: "Larger Icons", key: "Ctrl++", on: !list && zoom < sizes.length - 1, run: () => setZoom(zoom + 1) }, { text: "Smaller Icons", key: "Ctrl+−", on: !list && zoom > 0, run: () => setZoom(zoom - 1) }, null,
            by("A-Z", "name", false), by("Z-A", "name", true), by("Last Modified", "modified", false), by("First Modified", "modified", true), by("Size", "size", true)], x, y, true);
    }

    // ── The window's own background ────────────────────────────────────
    Image { anchors.fill: parent; source: "nebula.jpg"; fillMode: Image.PreserveAspectCrop; asynchronous: false }
    Rectangle { anchors.fill: parent; gradient: Gradient { GradientStop { position: 0; color: Look.a(Look.lowest, .50) } GradientStop { position: 1; color: Look.a(Look.lowest, .72) } } }

    // Headers move the window.
    component Handle: MouseArea { onPressed: win.startSystemMove(); onDoubleClicked: win.visibility === Window.Maximized ? win.showNormal() : win.showMaximized() }

    // ── Sidebar ────────────────────────────────────────────────────────
    Rectangle {
        id: bar
        width: win.side
        height: parent.height
        visible: width > 0
        clip: true
        color: Look.a(Look.lowest, .62)
        Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: Look.a(Look.primary, .28) }
        Handle { width: parent.width; height: 46 }
        Btn { x: 5; y: 6; icon: "system-search"; tip: "Search Everywhere"; checked: win.searching; onClicked: { if (!win.searching && win.tab.path !== Backend.home) win.go(Backend.home); win.toggleSearch(); } }
        Text { anchors.horizontalCenter: parent.horizontalCenter; y: 23 - height / 2; text: "Files"; color: Look.primary; font { family: Look.titleFont; pixelSize: Look.size; weight: Font.DemiBold; letterSpacing: 2 } }
        Btn { x: parent.width - 41; y: 6; icon: "open-menu"; tip: "Main Menu"; onClicked: win.mainMenu(x + width / 2, 52) }
        Flickable {
            y: 52
            width: parent.width; height: parent.height - y
            contentHeight: rows.height + 12
            boundsBehavior: Flickable.StopAtBounds
            Column {
                id: rows
                x: 6
                width: parent.width - 13
                spacing: 2
                Repeater {
                    model: Backend.places
                    Item {
                        id: place
                        required property var modelData
                        required property int index
                        readonly property bool first: index > 0 && modelData.group !== Backend.places[index - 1].group
                        readonly property bool here: win.tab.path.toLowerCase() === modelData.path.toLowerCase() && !win.searching
                        width: rows.width
                        height: first ? 49 : 36
                        Rectangle { visible: place.first; y: 6; width: parent.width; height: 1; color: Qt.rgba(1, 1, 1, .14) }
                        Rectangle {
                            y: place.first ? 13 : 0
                            width: parent.width; height: 36; radius: 12
                            color: Look.a(Look.primary, hit.containsMouse && !place.here || drop.containsDrag ? .10 : 0)
                            border.color: drop.containsDrag ? Look.primary : "transparent"
                            Behavior on color { ColorAnimation { duration: 180 } }
                            Rectangle {
                                anchors.fill: parent; radius: 12
                                opacity: place.here ? 1 : 0
                                Behavior on opacity { NumberAnimation { duration: 180 } }
                                gradient: Gradient { orientation: Gradient.Horizontal; GradientStop { position: 0; color: Look.a(Look.primary, .42) } GradientStop { position: 1; color: Look.a(Look.primary, .08) } }
                                // CSS's inset 3px 0 shadow follows the round corners
                                Item { width: 12; height: parent.height; clip: true; Rectangle { width: 40; height: parent.height; radius: 12; color: "transparent"; border { color: Look.primary; width: 3 } visible: false }
                                    Canvas { anchors.fill: parent; property color c: Look.primary; onCChanged: requestPaint(); onPaint: { const g = getContext("2d"), h = height; g.reset(); g.fillStyle = c; g.beginPath(); g.moveTo(12, 0); g.arc(12, 12, 12, -Math.PI / 2, Math.PI, true); g.lineTo(0, h - 12); g.arc(12, h - 12, 12, Math.PI, Math.PI / 2, true); g.arc(15, h - 12, 12, Math.PI / 2, Math.PI, false); g.lineTo(3, 12); g.arc(15, 12, 12, Math.PI, -Math.PI / 2, false); g.closePath(); g.fill(); } }
                                }
                            }
                            Sym { x: 14; anchors.verticalCenter: parent.verticalCenter; name: place.modelData.icon; color: place.here ? Look.tertiary : Look.secondary }
                            Text { x: 38; anchors.verticalCenter: parent.verticalCenter; width: parent.width - x - (place.modelData.eject ? 34 : 8); elide: Text.ElideRight; text: place.modelData.name; color: Look.text; font { family: Look.font; pixelSize: Look.size } }
                            MouseArea {
                                id: hit
                                anchors.fill: parent; hoverEnabled: true; acceptedButtons: Qt.LeftButton | Qt.MiddleButton | Qt.RightButton
                                onClicked: m => {
                                    const p = place.modelData.path;
                                    if (m.button === Qt.MiddleButton) { if (p !== "network:") win.newTab(p); }
                                    else if (m.button === Qt.RightButton) { const q = mapToItem(win.overlay, m.x, m.y), l = [{ text: "Open", run: () => win.go(p) }]; if (p !== "network:") l.push({ text: "Open in New Tab", run: () => win.newTab(p) }, { text: "Open in New Window", run: () => Backend.newWindow(p) }); if (p === "trash:") l.push(null, { text: "Empty Trash…", run: win.clean }); if (place.modelData.eject) l.push(null, { text: "Eject", run: () => Backend.eject(p) }); menu.open(l, q.x, q.y); }
                                    else { win.go(p); win.focusFiles(); }
                                }
                            }
                            Btn { visible: !!place.modelData.eject; implicitWidth: 28; implicitHeight: 28; icon: "media-eject"; tip: "Eject"; anchors { right: parent.right; rightMargin: 4; verticalCenter: parent.verticalCenter } onClicked: Backend.eject(place.modelData.path) }
                            DropArea { id: drop; anchors.fill: parent; enabled: place.modelData.path.indexOf(":") !== place.modelData.path.length - 1 || place.modelData.path === "trash:"; onDropped: d => { if (!d.hasUrls) return; if (place.modelData.path === "trash:") win.trash(false); else Backend.bring(d.urls, place.modelData.path, win.moving(d, place.modelData.path)); d.accept(); } }
                        }
                    }
                }
            }
        }
    }
    // Within a drive files move, to another they're copied, unless Ctrl or Shift says otherwise.
    function moving(d, dir) {
        if (d.modifiers & Qt.ControlModifier) return false;
        if (d.modifiers & Qt.ShiftModifier) return true;
        const p = decodeURIComponent(String(d.urls[0])).replace(/^file:\/\/\/?/, "").toLowerCase(), t = dir.replace(/^\//, "").toLowerCase();
        return p.slice(0, 2) === t.slice(0, 2) || p[1] !== ":";
    }

    // ── The other side ─────────────────────────────────────────────────
    Item {
        id: main
        x: win.side
        width: parent.width - x
        height: parent.height

        Handle { width: parent.width; height: 46 }
        Btn { x: 6; y: 6; icon: "go-previous"; tip: "Back"; on: win.tab.back.length > 0; onClicked: win.back() }
        Btn { x: 46; y: 6; icon: "go-next"; tip: "Forward"; on: win.tab.forward.length > 0; onClicked: win.forward() }

        // The path; or a field to type one, or to search with
        Rectangle {
            id: path
            readonly property real from: 86
            readonly property real to: tools.x - 6
            readonly property real most: 865
            width: Math.min(most, to - from)
            x: Math.max(from, Math.min(to - width, (main.width - width) / 2))
            y: 6
            height: 34
            radius: 17
            color: Look.a(Look.lowest, .60)
            readonly property bool active: search.activeFocus || pathField.activeFocus
            border { color: active ? Look.primary : Look.a(Look.primary, .35); width: active ? 2 : 1 }
            Behavior on border.color { ColorAnimation { duration: 150 } }

            MouseArea { anchors.fill: parent; enabled: !win.searching && !win.typing; onClicked: win.editPath() }
            Flickable {
                id: crumbs
                visible: !win.searching && !win.typing
                anchors { fill: parent; leftMargin: 6; rightMargin: 38 }
                contentWidth: line.width
                contentX: Math.max(0, line.width - width)
                clip: true
                interactive: false
                Row {
                    id: line
                    height: parent.height
                    Repeater {
                        id: parts
                        model: Backend.crumbs(win.tab.path || "/")
                        Row {
                            id: part
                            required property var modelData
                            required property int index
                            readonly property bool last: index === parts.count - 1
                            height: line.height
                            Text { visible: part.index > 0; anchors.verticalCenter: parent.verticalCenter; text: "/"; color: Look.a(Look.text, .4); font { family: Look.font; pixelSize: Look.size } leftPadding: 1; rightPadding: 1 }
                            Rectangle {
                                anchors.verticalCenter: parent.verticalCenter
                                height: 24; radius: 12
                                width: inner.width + 16
                                color: Look.a(Look.primary, over.containsMouse && !part.last || onto.containsDrag ? .18 : 0)
                                Row {
                                    id: inner
                                    x: 8; height: parent.height; spacing: 6
                                    Sym { visible: !!part.modelData.icon; name: part.modelData.icon; anchors.verticalCenter: parent.verticalCenter; color: Look.text }
                                    Text { anchors.verticalCenter: parent.verticalCenter; text: part.modelData.name; color: part.last ? Look.primary : Look.a(Look.text, .85); font { family: Look.font; pixelSize: Look.size; weight: part.last ? Font.Bold : Font.Normal } }
                                }
                                MouseArea { id: over; anchors.fill: parent; hoverEnabled: true; acceptedButtons: Qt.LeftButton | Qt.MiddleButton; onClicked: m => m.button === Qt.MiddleButton ? win.newTab(part.modelData.path) : part.last ? win.editPath() : win.go(part.modelData.path, win.tab.path) }
                                DropArea { id: onto; anchors.fill: parent; enabled: !part.last; onDropped: d => { if (d.hasUrls) { Backend.bring(d.urls, part.modelData.path, win.moving(d, part.modelData.path)); d.accept(); } } }
                            }
                        }
                    }
                }
            }
            Btn { visible: !win.searching && !win.typing; anchors { right: parent.right; verticalCenter: parent.verticalCenter } icon: "view-more"; tip: "Current Folder Menu"; onClicked: { const p = mapToItem(win.overlay, width / 2, height); win.folderMenu(p.x, p.y + 6, true); } }

            Sym { visible: win.searching; x: 12; anchors.verticalCenter: parent.verticalCenter; name: "system-search" }
            Field {
                id: search
                visible: win.searching
                anchors { fill: parent; leftMargin: 36; rightMargin: 40 }
                onTextEdited: wait.restart()
                onAccepted: { wait.stop(); model.query = text.trim(); if (model.count) { win.only(0); win.focusFiles(); } }
                Keys.onEscapePressed: win.toggleSearch()
                Keys.onDownPressed: if (model.count) { win.only(0); win.focusFiles(); }
                Timer { id: wait; interval: 220; onTriggered: model.query = search.text.trim() }
            }
            Btn { visible: win.searching && !!search.text; anchors { right: parent.right; verticalCenter: parent.verticalCenter } icon: "edit-clear"; onClicked: { search.text = ""; model.query = ""; search.forceActiveFocus(); } }

            Field {
                id: pathField
                visible: win.typing
                anchors { fill: parent; leftMargin: 14; rightMargin: 14 }
                onActiveFocusChanged: if (!activeFocus) win.typing = false
                Keys.onEscapePressed: { win.typing = false; win.focusFiles(); }
                onAccepted: { const p = Backend.resolve(text, win.tab.path); if (p) { win.typing = false; win.go(p); win.focusFiles(); } else note.say("There is no “" + text + "”."); }
            }
        }

        Row {
            id: tools
            y: 6
            x: parent.width - width - 6
            spacing: 6
            Btn { visible: !win.searching; icon: "folder-search"; tip: "Search Current Folder"; onClicked: win.toggleSearch() }
            Row {
                Btn { icon: win.list ? "view-grid" : "view-list"; tip: win.list ? "Grid View" : "List View"; onClicked: win.setList(!win.list) }
                Rectangle { width: 1; height: 20; anchors.verticalCenter: parent.verticalCenter; color: Qt.rgba(1, 1, 1, .15) }
                Btn { implicitWidth: 24; icon: "pan-down"; tip: "View Options"; onClicked: { const p = mapToItem(win.overlay, width / 2, height); win.viewMenu(p.x, p.y + 6); } }
            }
            Item { width: 6; height: 34 }
            Btn { implicitWidth: 24; implicitHeight: 24; anchors.verticalCenter: parent.verticalCenter; filled: true; icon: "window-close"; tip: "Close"; onClicked: win.close() }
            Item { width: 0; height: 34 }
        }

        // Tabs
        Row {
            id: tabRow
            visible: win.tabs.length > 1
            y: 46
            x: 6
            height: visible ? 36 : 0
            spacing: 4
            Repeater {
                model: win.tabs.length
                Rectangle {
                    id: one
                    required property int index
                    readonly property bool now: index === win.current
                    width: Math.min(260, (main.width - 12) / win.tabs.length - 4); height: 32; radius: 12
                    color: now ? Look.a(Look.primary, .24) : Look.a(Look.primary, tabHit.containsMouse ? .11 : .05)
                    border.color: Look.a(Look.primary, now ? .45 : .15)
                    Text { anchors { fill: parent; leftMargin: 30; rightMargin: 30 } horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; elide: Text.ElideRight; text: Backend.titleOf(win.tabs[one.index]?.path ?? ""); color: Look.text; font { family: Look.font; pixelSize: Look.size; weight: one.now ? Font.Bold : Font.Normal } }
                    MouseArea { id: tabHit; anchors.fill: parent; hoverEnabled: true; acceptedButtons: Qt.LeftButton | Qt.MiddleButton; onClicked: m => m.button === Qt.MiddleButton ? win.closeTab(one.index) : win.pick(one.index) }
                    Btn { visible: tabHit.containsMouse || one.now; implicitWidth: 24; implicitHeight: 24; icon: "window-close"; anchors { right: parent.right; rightMargin: 4; verticalCenter: parent.verticalCenter } onClicked: win.closeTab(one.index) }
                }
            }
        }

        // The columns' names
        Item {
            id: heads
            visible: win.list && model.count > 0
            y: 46 + tabRow.height
            x: 24
            width: parent.width - 48
            height: visible ? 31 : 0
            component Head: Text {
                property string by
                readonly property bool now: model.sort === by
                anchors.verticalCenter: parent.verticalCenter
                color: Look.a(Look.text, headHit.containsMouse ? .9 : .5)
                font { family: Look.font; pixelSize: 11; weight: Font.Bold }
                Sym { visible: parent.now; size: 14; x: parent.implicitWidth + 6; anchors.verticalCenter: parent.verticalCenter; name: model.descending ? "pan-down" : "pan-up"; color: parent.color }
                MouseArea { id: headHit; anchors.fill: parent; anchors.margins: -6; hoverEnabled: true; onClicked: win.setSort(parent.by, parent.now ? !model.descending : false) }
            }
            Head { x: 6; text: "Name"; by: "name" }
            Head { x: heads.width - 238; text: "Size"; by: "size" }
            Head { x: heads.width - 166; text: "Modified"; by: "modified" }
        }

        // The files
        Item {
            id: area
            y: heads.visible ? heads.y + heads.height : 46 + tabRow.height
            width: parent.width
            height: parent.height - y
            clip: true

            ListView {
                id: view
                readonly property int pad: win.list ? 24 : 15
                readonly property int icon: win.sizes[win.zoom]
                readonly property int cols: win.list ? 1 : Math.max(1, Math.floor((width - 30) / (icon + 48)))
                readonly property int cellWidth: win.list ? width - 48 : Math.floor((width - 30) / cols)
                anchors.fill: parent
                interactive: false
                topMargin: win.list ? 15 : 18
                bottomMargin: 60
                cacheBuffer: 600
                model: Math.ceil(model_.count / cols)
                readonly property var model_: model
                spacing: win.list ? 8 : 6
                delegate: Item {
                    id: strip
                    required property int index
                    readonly property int start: index * view.cols
                    width: view.width
                    height: { let h = 0; for (let i = 0; i < cells.count; i++) h = Math.max(h, cells.itemAt(i)?.implicitHeight ?? 0); return h || (win.list ? 44 : view.icon + 52); }
                    function cell(c) { return cells.itemAt(c); }
                    Repeater {
                        id: cells
                        model: Math.min(view.cols, view.model_.count - strip.start)
                        Entry {
                            required property int index
                            readonly property int n: strip.start + index
                            f: { win.tick; Backend.starred; return view.model_.get(n); }
                            list: win.list
                            icon: view.icon
                            selected: !!win.sel[f?.path]
                            hovered: hand.over === n && !hand.banding && !hand.holding
                            target: catcher.over === n
                            width: win.list ? view.cellWidth : implicitWidth
                            height: implicitHeight
                            x: view.pad + index * view.cellWidth + (view.cellWidth - width) / 2
                        }
                    }
                }
            }
            NumberAnimation { id: glide; target: view; property: "contentY"; duration: 180; easing.type: Easing.OutCubic; property real goal: 0; to: goal }
            function lowest() { return view.originY - view.topMargin; }
            function scroll(by, now) {
                const top = lowest(), end = Math.max(top, view.originY + view.contentHeight + view.bottomMargin - view.height);
                const to = Math.max(top, Math.min(end, (glide.running ? glide.goal : view.contentY) + by));
                if (now) { glide.stop(); view.contentY = to; } else { glide.stop(); glide.goal = to; glide.start(); }
            }
            // Which file is at a point, -1 for none
            function at(x, y) {
                const s = view.itemAt(x, y + view.contentY);
                if (!s) return -1;
                const c = win.list ? 0 : Math.floor((x - view.pad) / view.cellWidth), e = s.cell(c);
                return e && x >= e.x && x <= e.x + e.width && y + view.contentY - s.y <= e.height ? s.start + c : -1;
            }

            MouseArea {
                id: hand
                anchors.fill: parent
                hoverEnabled: true
                acceptedButtons: Qt.LeftButton | Qt.RightButton | Qt.MiddleButton | Qt.BackButton | Qt.ForwardButton
                property int over: -1
                property bool banding: false
                property bool holding: false
                property bool late: false // a press on one of many: it becomes the only one if this wasn't a drag
                property point from
                property var before: ({})
                onExited: over = -1
                onPressed: m => {
                    win.focusFiles();
                    if (m.button === Qt.BackButton) { win.back(); return; }
                    if (m.button === Qt.ForwardButton) { win.forward(); return; }
                    from = Qt.point(m.x, m.y + view.contentY);
                    late = false;
                    const i = area.at(m.x, m.y);
                    if (i < 0) {
                        if (!(m.modifiers & (Qt.ControlModifier | Qt.ShiftModifier))) win.sel = ({});
                        before = win.sel;
                        if (m.button === Qt.RightButton) { const p = mapToItem(win.overlay, m.x, m.y); win.folderMenu(p.x, p.y); }
                        return;
                    }
                    const f = model.get(i);
                    if (win.list && m.button === Qt.LeftButton && m.x > view.pad + view.cellWidth - 36) { Backend.star([f.path], !f.starred); return; }
                    if (m.button === Qt.LeftButton && m.modifiers & Qt.ShiftModifier) win.range(i, m.modifiers & Qt.ControlModifier);
                    else if (m.button === Qt.LeftButton && m.modifiers & Qt.ControlModifier) win.toggle(i);
                    else if (win.sel[f.path]) { late = m.button === Qt.LeftButton; win.cursor = i; }
                    else win.only(i);
                    if (m.button === Qt.RightButton) { const p = mapToItem(win.overlay, m.x, m.y); win.fileMenu(p.x, p.y); }
                    if (m.button === Qt.MiddleButton && f.isDir) win.newTab(f.path);
                }
                onPositionChanged: m => {
                    if (!(pressedButtons & Qt.LeftButton)) { over = area.at(m.x, m.y); return; }
                    const far = Math.abs(m.x - from.x) + Math.abs(m.y + view.contentY - from.y) > 8;
                    if (banding) { band.to(m.x, m.y); return; }
                    if (!far || holding) return;
                    if (area.at(from.x, from.y - view.contentY) < 0) { banding = true; band.to(m.x, m.y); }
                    else if (win.chosen.length && !win.inTrash) { late = false; holding = true; held.grabToImage(r => { held.Drag.imageSource = r.url; held.Drag.active = true; held.Drag.startDrag(Qt.CopyAction | Qt.MoveAction); }); }
                }
                onReleased: { banding = false; if (late && over >= -1) { const i = area.at(mouseX, mouseY); if (i >= 0) win.only(i); } late = false; holding = false; }
                onCanceled: { banding = false; holding = false; }
                onDoubleClicked: m => { if (m.button !== Qt.LeftButton || m.modifiers) return; const i = area.at(m.x, m.y); if (i >= 0) win.open(model.get(i)); }
                onWheel: w => {
                    if (w.modifiers & Qt.ControlModifier) { if (w.angleDelta.y) win.setZoom(win.zoom + (w.angleDelta.y > 0 ? 1 : -1)); return; }
                    if (w.pixelDelta.y) area.scroll(-w.pixelDelta.y, true); else area.scroll(-w.angleDelta.y, false);
                }
            }
            Rectangle {
                id: band
                visible: hand.banding
                radius: 8
                color: Look.a(Look.primary, .18)
                border.color: Look.primary
                property real mx; property real my
                function to(x, y) {
                    mx = x; my = y;
                    if (y < 24) area.scroll(-14, true); else if (y > area.height - 24) area.scroll(14, true);
                    const y0 = hand.from.y - view.contentY;
                    band.x = Math.min(x, hand.from.x); band.width = Math.abs(x - hand.from.x);
                    band.y = Math.min(y, y0); band.height = Math.abs(y - y0);
                    const s = Object.assign({}, hand.before), rows = Math.ceil(model.count / view.cols);
                    for (let r = 0; r < rows; r++) {
                        const row = view.itemAtIndex(r);
                        if (!row) continue;
                        const top = row.y - view.contentY;
                        for (let c = 0; c < view.cols; c++) {
                            const e = row.cell(c);
                            if (e && top < band.y + band.height && top + e.height > band.y && e.x < band.x + band.width && e.x + e.width > band.x) s[e.f.path] = true;
                        }
                    }
                    win.sel = s;
                }
            }
            DropArea {
                id: catcher
                anchors.fill: parent
                enabled: !win.virtual
                property int over: -1
                function look(d) { const i = area.at(d.x, d.y), f = i >= 0 ? model.get(i) : null; over = f && f.isDir && !win.sel[f.path] ? i : -1; }
                onPositionChanged: d => look(d)
                onExited: over = -1
                onDropped: d => {
                    look(d);
                    const dir = over >= 0 ? model.get(over).path : win.tab.path;
                    over = -1;
                    if (d.hasUrls) { Backend.bring(d.urls, dir, win.moving(d, dir)); d.accept(); }
                }
            }
            Rectangle { // scrollbar
                readonly property real all: view.contentHeight + view.topMargin + view.bottomMargin
                visible: all > view.height + 1
                x: parent.width - 7; width: 4; radius: 2
                height: Math.max(40, view.height * view.height / all)
                y: (view.height - height) * Math.max(0, Math.min(1, (view.contentY - area.lowest()) / (all - view.height)))
                color: Look.a(Look.text, grip.containsMouse || grip.pressed ? .55 : .3)
                MouseArea {
                    id: grip
                    anchors.fill: parent; anchors.margins: -5; hoverEnabled: true
                    property real start
                    onPressed: m => start = m.y
                    onPositionChanged: m => { if (pressed) area.scroll((m.y - start) * (parent.all - view.height) / (view.height - parent.height), true); }
                }
            }

            Column {
                anchors.centerIn: parent
                spacing: 14
                visible: model.count === 0 && (!model.loading || !!model.error)
                Sym { anchors.horizontalCenter: parent.horizontalCenter; size: 128; color: Look.a(Look.text, .55); name: model.query ? "system-search" : win.tab.path === "trash:" ? "user-trash" : win.tab.path === "starred:" ? "starred" : win.tab.path === "recent:" ? "document-open-recent" : "folder" }
                Text { anchors.horizontalCenter: parent.horizontalCenter; text: model.error || (model.query ? "No Results Found" : win.tab.path === "trash:" ? "Trash is Empty" : win.tab.path === "starred:" ? "No Starred Files" : win.tab.path === "recent:" ? "No Recent Files" : "Folder is Empty"); color: Look.text; font { family: Look.font; pixelSize: 25; weight: Font.ExtraBold } }
                Text { anchors.horizontalCenter: parent.horizontalCenter; visible: !!model.query; text: "Try a different search"; color: Look.a(Look.text, .85); font { family: Look.font; pixelSize: Look.size } }
            }
            Btn { visible: win.inTrash && model.count > 0; implicitWidth: 130; filled: true; anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom; bottomMargin: 10 } onClicked: win.clean(); Text { anchors.centerIn: parent; text: "Empty Trash…"; color: Look.text; font { family: Look.font; pixelSize: Look.size; weight: Font.Bold } } }

            // What's selected, in a few words
            Rectangle {
                id: floating
                readonly property string words: {
                    const l = win.files();
                    if (!l.length) return model.loading && model.query ? "Searching…" : "";
                    if (l.length === 1) return "“" + l[0].name + "” selected" + (l[0].isDir ? (l[0].items >= 0 ? "  (containing " + l[0].size + ")" : "") : "  (" + l[0].size + ")");
                    const plain = l.filter(f => !f.isDir);
                    return l.length + " items selected" + (plain.length ? "  (" + Backend.sizeText(plain.reduce((n, f) => n + f.bytes, 0)) + ")" : "");
                }
                property string shown
                onWordsChanged: if (words) shown = words
                anchors { right: parent.right; bottom: parent.bottom; margins: 4 }
                width: Math.min(parent.width - 8, says.implicitWidth + 36); height: 28; radius: 14
                color: Look.container
                border.color: Look.a(Look.primary, .45)
                opacity: words && !note.up ? 1 : 0
                visible: opacity > 0
                Behavior on opacity { NumberAnimation { duration: 150 } }
                Text { id: says; anchors.centerIn: parent; width: Math.min(implicitWidth, parent.width - 24); elide: Text.ElideMiddle; textFormat: Text.PlainText; text: floating.shown; color: Look.text; font { family: Look.font; pixelSize: Look.size } }
            }
            Rectangle {
                id: note
                property bool up: false
                function say(t) { noteText.text = t; up = true; noteTime.restart(); }
                anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom; bottomMargin: up ? 18 : -50 }
                Behavior on anchors.bottomMargin { NumberAnimation { duration: 260; easing.type: Easing.OutBack } }
                width: noteText.implicitWidth + 40; height: 40; radius: 20
                color: Look.container
                border.color: Look.a(Look.primary, .45)
                Text { id: noteText; anchors.centerIn: parent; textFormat: Text.PlainText; color: Look.text; font { family: Look.font; pixelSize: Look.size } }
                Timer { id: noteTime; interval: 3500; onTriggered: note.up = false }
            }
        }
    }
    property int tick: 0
    Connections { target: model; function onListed() { win.tick++; } }

    // What is held while dragging
    Item {
        id: held
        z: -1
        width: 96; height: 96
        opacity: .01
        Drag.dragType: Drag.Automatic
        Drag.supportedActions: Qt.CopyAction | Qt.MoveAction
        Drag.proposedAction: Qt.MoveAction
        Drag.mimeData: ({ "text/uri-list": win.chosen.map(p => Backend.url(p).toString()).join("\r\n") })
        Drag.onDragFinished: { Drag.active = false; hand.holding = false; model.refresh(); }
        Image { anchors.fill: parent; source: win.files().length ? "image://files/" + encodeURIComponent("96/" + win.files()[0].icon) : ""; sourceSize: Qt.size(96, 96) }
        Rectangle { visible: win.chosen.length > 1; anchors { right: parent.right; bottom: parent.bottom } width: 26; height: 26; radius: 13; color: Look.primary; Text { anchors.centerIn: parent; text: win.chosen.length; color: Look.c.on_primary ?? "black"; font { family: Look.font; pixelSize: 13; weight: Font.Bold } } }
    }

    // ── Keys ───────────────────────────────────────────────────────────
    Item {
        id: keys
        focus: true
        Keys.onPressed: k => {
            const ctrl = k.modifiers & Qt.ControlModifier, shift = k.modifiers & Qt.ShiftModifier, alt = k.modifiers & Qt.AltModifier;
            const steps = { [Qt.Key_Left]: win.list ? 0 : -1, [Qt.Key_Right]: win.list ? 0 : 1, [Qt.Key_Up]: -view.cols, [Qt.Key_Down]: view.cols };
            k.accepted = true;
            if (alt && k.key === Qt.Key_Left || k.key === Qt.Key_Back) win.back();
            else if (alt && k.key === Qt.Key_Right || k.key === Qt.Key_Forward) win.forward();
            else if (alt && k.key === Qt.Key_Up || k.key === Qt.Key_Backspace) win.up();
            else if (alt && k.key === Qt.Key_Home) win.go(Backend.home);
            else if (alt && (k.key === Qt.Key_Return || k.key === Qt.Key_Enter)) Backend.properties(win.chosen[0] ?? win.tab.path);
            else if (steps[k.key] !== undefined || k.key === Qt.Key_Home || k.key === Qt.Key_End || k.key === Qt.Key_PageUp || k.key === Qt.Key_PageDown) {
                if (!model.count) return;
                const page = view.cols * Math.max(1, Math.floor(view.height / ((win.list ? 44 : view.icon + 52) + view.spacing)));
                let i = k.key === Qt.Key_Home ? 0 : k.key === Qt.Key_End ? model.count - 1 : win.cursor < 0 ? 0 : win.cursor + (k.key === Qt.Key_PageUp ? -page : k.key === Qt.Key_PageDown ? page : steps[k.key]);
                if (i < 0 || i >= model.count) { if (Math.abs(steps[k.key] ?? 9) === 1 || !(k.key === Qt.Key_PageUp || k.key === Qt.Key_PageDown || k.key === Qt.Key_Down)) return; i = Math.max(0, Math.min(model.count - 1, i)); }
                if (shift) win.range(i, false); else win.only(i);
                win.reveal(i);
            }
            else if (k.key === Qt.Key_Return || k.key === Qt.Key_Enter) { const f = win.files()[0]; if (ctrl && f && f.isDir) win.newTab(f.path); else if (shift && f && f.isDir) Backend.newWindow(f.path); else win.openChosen(); }
            else if (k.key === Qt.Key_Delete) win.trash(shift);
            else if (k.key === Qt.Key_F2) win.rename();
            else if (k.key === Qt.Key_F5 || ctrl && k.key === Qt.Key_R) model.refresh();
            else if (k.key === Qt.Key_F10 || k.key === Qt.Key_Menu) { if (win.chosen.length) win.fileMenu(win.side + 40, 90); else win.folderMenu(win.side + 40, 90); }
            else if (k.key === Qt.Key_Escape) { if (win.searching) win.toggleSearch(); else win.sel = ({}); }
            else if (ctrl && shift && k.key === Qt.Key_N) win.make(true);
            else if (ctrl && k.key === Qt.Key_N) Backend.newWindow(win.virtual ? Backend.home : win.tab.path);
            else if (ctrl && k.key === Qt.Key_T) win.newTab(win.tab.path);
            else if (ctrl && k.key === Qt.Key_W) win.closeTab(win.current);
            else if (ctrl && (k.key === Qt.Key_Tab || k.key === Qt.Key_PageDown)) win.pick((win.current + 1) % win.tabs.length);
            else if (ctrl && k.key === Qt.Key_Backtab) win.pick((win.current - 1 + win.tabs.length) % win.tabs.length);
            else if (ctrl && k.key === Qt.Key_A) win.all();
            else if (ctrl && k.key === Qt.Key_C) { if (win.chosen.length) Backend.copy(win.chosen, false); }
            else if (ctrl && k.key === Qt.Key_X) { if (win.chosen.length && !win.inTrash) Backend.copy(win.chosen, true); }
            else if (ctrl && k.key === Qt.Key_V) { if (!win.virtual) Backend.paste(win.tab.path); }
            else if (ctrl && k.key === Qt.Key_F) win.toggleSearch();
            else if (ctrl && k.key === Qt.Key_L) win.editPath();
            else if (ctrl && k.key === Qt.Key_H) win.setHidden(!model.hidden);
            else if (ctrl && k.key === Qt.Key_1) win.setList(true);
            else if (ctrl && k.key === Qt.Key_2) win.setList(false);
            else if (ctrl && (k.key === Qt.Key_Plus || k.key === Qt.Key_Equal)) win.setZoom(win.zoom + 1);
            else if (ctrl && k.key === Qt.Key_Minus) win.setZoom(win.zoom - 1);
            else if (ctrl && k.key === Qt.Key_0) win.setZoom(3);
            else if (ctrl && k.key === Qt.Key_Question) win.shortcuts();
            else if (k.text && !ctrl && !alt && k.text.charCodeAt(0) > 32) { // typing searches
                win.searching = true;
                search.forceActiveFocus();
                search.text = k.text;
                search.cursorPosition = 1;
                wait.restart();
            }
            else k.accepted = false;
        }
    }
    Item { id: overlayItem; anchors.fill: parent; z: 10 }
    Menu { id: menu }
    Ask { id: ask }
}
