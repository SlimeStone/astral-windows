#include "wm.h"
#include "io.h"
#include "paths.h"
#include "window.h"
#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <cmath>
extern "C" {
#include "lua.h"
#include "lauxlib.h"
}
void runLuaRef(lua_State *L, int ref);

static constexpr int kSpecial = -99;

Wm *Wm::get() { static Wm *w = new Wm; return w; }

Wm::Wm()
{
    QQmlEngine::setObjectOwnership(this, QQmlEngine::CppOwnership);
    refreshMonitors();
    workspace(1, true);
    m_frame.setTimerType(Qt::PreciseTimer);
    m_frame.setInterval(4);
    connect(&m_frame, &QTimer::timeout, this, &Wm::step);
    m_arrange.setSingleShot(true);
    m_arrange.setInterval(0);
    connect(&m_arrange, &QTimer::timeout, this, [this] { arrange(); });
    connect(qGuiApp, &QGuiApplication::screenAdded, this, &Wm::refreshMonitors);
    connect(qGuiApp, &QGuiApplication::screenRemoved, this, &Wm::refreshMonitors, Qt::QueuedConnection);
}

// ── Life ────────────────────────────────────────────────────────────────────
void Wm::start()
{
    m_native = NativeWm::create(this);
    loadConfig();
    connect(m_native, &NativeWm::opened, this, &Wm::opened);
    connect(m_native, &NativeWm::gone, this, &Wm::closed);
    connect(m_native, &NativeWm::renamed, this, [this](quintptr id, const QString &t) {
        if (Win *w = win(id)) {
            w->title = t;
            emit w->top->titleChanged();
            emit w->top->m_wl.titleChanged();
            sendEvent("windowtitle", QString::number(id, 16));
            if (id == m_focused) sendEvent("activewindow", w->cls + "," + t);
        }
    });
    connect(m_native, &NativeWm::focused, this, &Wm::setFocused);
    connect(m_native, &NativeWm::hovered, this, [this](quintptr id) {
        if (id != m_focused && opt("input:follow_mouse", 1).toInt() == 1 && win(id)) m_native->focus(id);
    });
    connect(m_native, &NativeWm::minimizeChanged, this, [this](quintptr id, bool on) {
        Win *w = win(id);
        if (!w || w->minimized == on) return;
        w->minimized = on;
        w->applied = false;
        emit w->top->m_wl.minimizedChanged();
        arrange();
    });
    connect(m_native, &NativeWm::userMoved, this, [this](quintptr id, const QRectF &r, bool done) {
        Win *w = win(id);
        if (!w) return;
        w->animating = false;
        w->now = r;
        if (w->floating) { w->floatRect = r; w->rect = r; decorate(); }
        if (!done) return;
        if (!w->floating) {
            // Dropped on another tile: trade places with it.
            auto &l = m_order[w->ws];
            const QPointF c = m_native->cursor();
            for (quintptr o : std::as_const(l))
                if (o != id && win(o) && win(o)->rect.contains(c)) { l.swapItemsAt(l.indexOf(id), l.indexOf(o)); break; }
            w->applied = false;
        }
        arrange();
        sendEvent("movewindow", QString::number(id, 16) + "," + QString::number(w->ws));
    });
    connect(m_native, &NativeWm::tileResized, this, [this](quintptr id, double dx, double) {
        Win *w = win(id);
        const HyprMonitor *m = w ? monitorOf(w->ws) : nullptr;
        if (!m || !m->screen) return;
        const double by = dx / m->screen->width();
        if (opt("general:layout", "dwindle").toString() == "scrolling") {
            if (w->width <= 0) w->width = w->rect.width() / m->screen->width();
            w->width = qBound(0.1, w->width + by, 1.0);
        } else {
            const bool first = m_order.value(w->ws).value(0) == id;
            m_mfact[w->ws] = qBound(0.1, m_mfact.value(w->ws, opt("master:mfact", 0.55).toDouble()) + (first ? by : -by), 0.9);
        }
        arrange(false);
    });
    connect(m_native, &NativeWm::fullscreenAsked, this, [this](quintptr id, bool on) { if (win(id)) setFullscreen(id, on ? 2 : 0, false); });
    connect(m_native, &NativeWm::hotKey, this, &Wm::hotKey);
    connect(m_native, &NativeWm::swipe, this, &Wm::swipe);
    connect(m_native, &NativeWm::layoutChanged, this, [this] { sendEvent("activelayout", "keyboard," + m_native->keymap()); });
    m_native->start();
    bindsTouched();
    applyScreen();
    m_started = true;
    lua_getfield(lua, LUA_REGISTRYINDEX, "astral.start");
    if (lua_isfunction(lua, -1)) {
        if (lua_pcall(lua, 0, 0, 0) != LUA_OK) { qWarning() << "hyprland.start:" << lua_tostring(lua, -1); lua_pop(lua, 1); }
    } else {
        lua_pop(lua, 1);
    }
    arrange(false);
}
void Wm::stop()
{
    if (m_native) m_native->stop();
    delete m_native;
    m_native = nullptr;
}

void Wm::loadConfig()
{
    if (lua) lua_close(lua);
    config.clear(); anims.clear(); curves.clear(); binds.clear(); rules.clear();
    submap.clear(); configError.clear(); swipeRef = 0; swipeAction.clear();
    curves.insert("default", {0.0, 0.75, 0.15, 1.0});
    lua = luaL_newstate();
    openLuaApi(lua);
    const QString file = paths::home() + "/.config/hypr/hyprland.lua";
    if (!QFile::exists(file))
        configError = file + " is missing";
    else if (luaL_dofile(lua, file.toLocal8Bit().constData()) != LUA_OK) {
        configError = QString::fromUtf8(lua_tostring(lua, -1));
        lua_pop(lua, 1);
        qWarning().noquote() << "hyprland.lua:" << configError;
    }
    // Rules may have changed for the windows there are.
    for (Win *w : std::as_const(m_wins)) {
        w->opacityActive = w->opacityInactive = -1;
        for (const Rule &r : std::as_const(rules))
            if (r.active >= 0 && r.cls.match(w->cls).hasMatch()) { w->opacityActive = r.active; w->opacityInactive = r.inactive; }
    }
}
void Wm::runLua(const QString &code, QString *error)
{
    if (!lua) { *error = "error: no compositor"; return; }
    if (luaL_dostring(lua, code.toUtf8().constData()) != LUA_OK) {
        *error = "error: " + QString::fromUtf8(lua_tostring(lua, -1));
        lua_pop(lua, 1);
    }
}
void Wm::configTouched()
{
    if (!m_started) return;
    applyScreen();
    m_arrange.start();
}
void Wm::bindsTouched()
{
    if (!m_native) return;
    QList<HotKey> l;
    for (const Bind &b : std::as_const(binds))
        if (b.submap == submap) l << b.key;
    m_native->setHotKeys(l);
}
void Wm::setSubmap(const QString &n)
{
    submap = n == "reset" ? QString() : n;
    bindsTouched();
    sendEvent("submap", submap);
}
void Wm::hotKey(int id)
{
    for (const Bind &b : std::as_const(binds))
        if (b.key.id == id) { runLuaRef(lua, b.ref); return; }
}
void Wm::swipe(int phase, double dx)
{
    if (swipeAction == "lua" && swipeRef) {
        lua_rawgeti(lua, LUA_REGISTRYINDEX, swipeRef);
        lua_getfield(lua, -1, phase == 0 ? "start" : phase == 1 ? "update" : "finish");
        if (lua_isfunction(lua, -1)) {
            lua_newtable(lua);
            lua_newtable(lua);
            lua_pushnumber(lua, dx); lua_setfield(lua, -2, "x");
            lua_pushnumber(lua, 0); lua_setfield(lua, -2, "y");
            lua_setfield(lua, -2, "delta");
            if (lua_pcall(lua, 1, 0, 0) != LUA_OK) lua_pop(lua, 1);
        } else lua_pop(lua, 1);
        lua_pop(lua, 1);
        return;
    }
    if (swipeAction != "workspace") return;
    if (phase == 0) m_swipe = 0;
    m_swipe += dx;
    if (phase != 2) return;
    const double dist = opt("gestures:workspace_swipe_distance", 300).toDouble();
    if (std::abs(m_swipe) < dist * opt("gestures:workspace_swipe_cancel_ratio", 0.5).toDouble() * 0.6) return;
    const bool fwd = (m_swipe < 0) != opt("gestures:workspace_swipe_invert", true).toBool() ? false : true;
    focusWorkspace(fwd ? "r+1" : "r-1");
}
void Wm::execCommand(const QString &cmd)
{
    // What Hyprland starts at login and this program is, or does, itself.
    for (const char *own : {"polkit", "cliphist store", "qs-nothp", "wl-paste --watch"})
        if (cmd.contains(own)) return;
    // The shell's own calls needn't leave the process.
    static const QRegularExpression ipc("^\\s*(?:qs|quickshell) ipc call ([\\w-]+) ([\\w-]+)((?: [\\w.:-]+)*)\\s*$");
    if (const auto m = ipc.match(cmd); m.hasMatch()) {
        QString out;
        if (!IpcHandler::dispatch(QStringList{m.captured(1), m.captured(2)} + m.captured(3).split(' ', Qt::SkipEmptyParts), &out))
            qWarning().noquote() << cmd << "→" << out;
        return;
    }
    QString c = cmd;
    c.replace(QRegularExpression("(^|[\\s\"'])~/"), "\\1" + paths::home() + "/");
    startDetached({{"sh", "-c", c}, {}, false, {}});
}

// ── Monitors and workspaces ─────────────────────────────────────────────────
void Wm::refreshMonitors()
{
    QList<QObject *> keep;
    const auto screens = ShellScreen::all();
    for (int i = 0; i < screens.size(); ++i) {
        HyprMonitor *m = nullptr;
        for (QObject *o : m_monitors.values())
            if (static_cast<HyprMonitor *>(o)->screen == screens[i]) m = static_cast<HyprMonitor *>(o);
        if (!m) {
            m = new HyprMonitor(this);
            m->screen = screens[i];
            m->id = i;
            m->active = i + 1;
            workspace(m->active, true)->mon = i;
            connect(screens[i], &ShellScreen::geometryChanged, m, [this, m] { emit m->changed(); m_arrange.start(); });
        }
        keep << m;
    }
    m_monitors.setAll(keep);
    if (m_focusedMon >= keep.size()) { m_focusedMon = 0; emit focusedMonitorChanged(); }
    for (QObject *o : m_workspaces.values())
        if (static_cast<HyprWorkspace *>(o)->mon >= keep.size()) static_cast<HyprWorkspace *>(o)->mon = 0;
    if (m_started) m_arrange.start();
}
HyprMonitor *Wm::focusedMonitor() const { return static_cast<HyprMonitor *>(m_monitors.values().value(m_focusedMon)); }
HyprMonitor *Wm::monitorFor(ShellScreen *s) const
{
    for (QObject *o : m_monitors.values())
        if (static_cast<HyprMonitor *>(o)->screen == s) return static_cast<HyprMonitor *>(o);
    return nullptr;
}
HyprWorkspace *Wm::workspace(int id, bool make)
{
    int at = 0;
    for (QObject *o : m_workspaces.values()) {
        auto *w = static_cast<HyprWorkspace *>(o);
        if (w->id == id) return w;
        if (w->id < id) ++at;
    }
    if (!make) return nullptr;
    auto *w = new HyprWorkspace(this);
    w->id = id;
    w->mon = m_focusedMon;
    m_workspaces.insert(w, at);
    sendEvent("createworkspacev2", QStringLiteral("%1,%2").arg(id).arg(w->name()));
    return w;
}
HyprMonitor *Wm::monitorOf(int ws)
{
    HyprWorkspace *w = workspace(ws);
    return static_cast<HyprMonitor *>(m_monitors.values().value(w ? w->mon : m_focusedMon));
}
int Wm::activeWs() const { const HyprMonitor *m = focusedMonitor(); return m ? m->active : 1; }
HyprWorkspace *Wm::focusedWorkspace() const { return const_cast<Wm *>(this)->workspace(activeWs()); }
HyprToplevel *Wm::activeToplevel() const { Win *w = win(m_focused); return w ? w->top : nullptr; }

int Wm::resolveWs(const QString &spec) const
{
    const int cur = activeWs();
    if (spec.startsWith("special")) return kSpecial;
    if (spec == "previous") return m_prevWs;
    static const QRegularExpression rel("^([emr]?)([+-])(\\d+)$");
    if (const auto m = rel.match(spec); m.hasMatch()) {
        const int n = m.captured(3).toInt() * (m.captured(2) == "-" ? -1 : 1);
        if (m.captured(1) == "e" || m.captured(1) == "m") {
            QList<int> ids;
            for (QObject *o : m_workspaces.values()) if (static_cast<HyprWorkspace *>(o)->id > 0) ids << static_cast<HyprWorkspace *>(o)->id;
            const int at = ids.indexOf(cur);
            return ids.isEmpty() ? cur : ids[((at + n) % ids.size() + ids.size()) % ids.size()];
        }
        return qMax(1, cur + n);
    }
    bool ok = false;
    const int n = spec.toInt(&ok);
    return ok && n > 0 ? n : cur;
}
void Wm::dropEmpty()
{
    for (QObject *o : m_workspaces.values()) {
        auto *w = static_cast<HyprWorkspace *>(o);
        bool keep = false;
        for (QObject *m : m_monitors.values()) keep |= static_cast<HyprMonitor *>(m)->active == w->id || static_cast<HyprMonitor *>(m)->special == w->id;
        for (const Win *x : std::as_const(m_wins)) keep |= x->ws == w->id;
        if (keep) continue;
        m_workspaces.remove(w);
        sendEvent("destroyworkspacev2", QStringLiteral("%1,%2").arg(w->id).arg(w->name()));
        w->deleteLater();
    }
}
void Wm::changeWorkspace(HyprMonitor *m, int to)
{
    if (!m || to == m->active) return;
    const int from = m->active;
    m_prevWs = from;
    workspace(to, true)->mon = m_monitors.values().indexOf(m);
    m->active = to;
    m->special = 0;
    emit m->activeWorkspaceChanged();
    emit m->changed();
    emit focusedWorkspaceChanged();
    sendEvent("workspace", QString::number(to));
    sendEvent("workspacev2", QStringLiteral("%1,%1").arg(to));

    // Windows leave one way and arrive from the other ("slidefade 30%").
    const Anim a = anim("workspacesIn");
    double part = 1;
    if (const auto pc = QRegularExpression("(\\d+)%").match(a.style); pc.hasMatch()) part = pc.captured(1).toDouble() / 100;
    const double dx = m->screen->width() * part * (to > from ? 1 : -1);
    const bool fade = a.style.contains("fade");
    for (Win *w : std::as_const(m_wins)) {
        if (w->minimized || w->pinned) continue;
        if (w->ws == from && w->shown) {
            animate(w, w->rect.translated(-dx, 0), fade ? 0 : w->alphaNow, false, "workspacesOut", false);
        } else if (w->ws == to) {
            w->shown = true;
            w->now = w->rect.translated(dx, 0);
            w->alphaNow = fade ? 0 : 1;
            w->applied = false;
        }
    }
    arrange();
    dropEmpty();
    syncModels();
    // Keep the keyboard with what's in front.
    Win *best = nullptr;
    for (Win *w : std::as_const(m_wins))
        if (w->ws == to && !w->minimized && (!best || w->focusSerial > best->focusSerial)) best = w;
    if (m_native) m_native->focus(best ? best->id : 0);
    if (!best) setFocused(0);
}
void Wm::focusWorkspace(const QString &spec)
{
    const int to = resolveWs(spec);
    if (to == kSpecial) { toggleSpecial(); return; }
    HyprWorkspace *w = workspace(to);
    if (w && w->mon != m_focusedMon) {
        auto *m = static_cast<HyprMonitor *>(m_monitors.values().value(w->mon));
        if (m && m->active == to) {
            m_focusedMon = w->mon;
            emit focusedMonitorChanged();
            emit focusedWorkspaceChanged();
            return;
        }
    }
    changeWorkspace(focusedMonitor(), to);
}
void Wm::toggleSpecial()
{
    HyprMonitor *m = focusedMonitor();
    if (!m) return;
    m->special = m->special ? 0 : kSpecial;
    workspace(kSpecial, true)->mon = m_focusedMon;
    arrange();
    Win *best = nullptr;
    const int ws = m->special ? kSpecial : m->active;
    for (Win *w : std::as_const(m_wins)) if (w->ws == ws && (!best || w->focusSerial > best->focusSerial)) best = w;
    if (m_native && best) m_native->focus(best->id);
    dropEmpty();
}
void Wm::moveToWorkspace(quintptr id, const QString &spec, bool silent)
{
    Win *w = win(id);
    const int to = resolveWs(spec);
    if (!w || w->ws == to) return;
    m_order[w->ws].removeAll(id);
    w->ws = to;
    workspace(to, true);
    if (!w->floating) m_order[to].prepend(id);
    sendEvent("movewindowv2", QStringLiteral("%1,%2,%2").arg(QString::number(id, 16)).arg(to));
    sendEvent("movewindow", QStringLiteral("%1,%2").arg(QString::number(id, 16)).arg(to));
    if (!silent && to != kSpecial) changeWorkspace(monitorOf(to), to);
    else arrange();
    dropEmpty();
    syncModels();
    if (!silent) focusWindow(id);
}

// ── Windows ─────────────────────────────────────────────────────────────────
void Wm::opened(const Win &src)
{
    if (win(src.id)) return;
    auto *w = new Win(src);
    w->initialTitle = w->title;
    w->ws = activeWs();
    for (const Rule &r : std::as_const(rules)) {
        if (!r.cls.match(w->cls).hasMatch()) continue;
        if (r.active >= 0) { w->opacityActive = r.active; w->opacityInactive = r.inactive; }
        if (r.floating >= 0) w->floating = r.floating;
        if (r.ws) w->ws = r.ws;
    }
    w->top = new HyprToplevel(w->id, this);
    w->focusSerial = ++m_serial;
    m_wins.insert(w->id, w);
    workspace(w->ws, true);
    if (!w->floating) {
        auto &l = m_order[w->ws];
        const QString layout = opt("general:layout", "dwindle").toString();
        const int at = l.indexOf(m_focused);
        if (layout == "master" && opt("master:new_status", "slave").toString() == "master") l.prepend(w->id);
        else if (at >= 0) l.insert(at + 1, w->id);
        else l << w->id;
    }
    m_toplevels.insert(w->top);
    syncModels();
    sendEvent("openwindow", QStringLiteral("%1,%2,%3,%4").arg(QString::number(w->id, 16)).arg(w->ws).arg(w->cls, w->title));
    if (m_started) arrange();
}
void Wm::closed(quintptr id)
{
    Win *w = m_wins.take(id);
    if (!w) return;
    m_order[w->ws].removeAll(id);
    if (m_native) m_native->decorate(id, {}, {});
    m_toplevels.remove(w->top);
    emit w->top->m_wl.closed();
    w->top->deleteLater();
    const int ws = w->ws;
    delete w;
    if (m_focused == id) setFocused(0);
    sendEvent("closewindow", QString::number(id, 16));
    syncModels();
    arrange();
    dropEmpty();
    if (!m_focused && ws == activeWs()) refocus();
}
void Wm::refocus()
{
    if (!m_native) return;
    Win *best = nullptr;
    for (Win *w : std::as_const(m_wins))
        if (w->ws == activeWs() && !w->minimized && (!best || w->focusSerial > best->focusSerial)) best = w;
    if (best) m_native->focus(best->id);
}
void Wm::setFocused(quintptr id)
{
    Win *w = win(id);
    if (!w) id = 0;
    if (id == m_focused) return;
    Win *was = win(m_focused);
    m_focused = id;
    if (w) {
        w->focusSerial = ++m_serial;
        if (HyprWorkspace *ws = workspace(w->ws)) ws->last = id;
        HyprMonitor *m = monitorOf(w->ws);
        const int at = m_monitors.values().indexOf(m);
        if (at >= 0 && at != m_focusedMon) { m_focusedMon = at; emit focusedMonitorChanged(); emit focusedWorkspaceChanged(); }
        // Something raised a window from elsewhere: go to it.
        if (m && w->ws > 0 && m->active != w->ws) changeWorkspace(m, w->ws);
    }
    if (was) { emit was->top->activatedChanged(); emit was->top->m_wl.activatedChanged(); }
    if (w) { emit w->top->activatedChanged(); emit w->top->m_wl.activatedChanged(); }
    emit activeToplevelChanged();
    sendEvent("activewindow", w ? w->cls + "," + w->title : ",");
    sendEvent("activewindowv2", w ? QString::number(id, 16) : QString());
    arrange();
}
void Wm::focusWindow(quintptr id)
{
    Win *w = win(id);
    if (!w || !m_native) return;
    if (w->minimized) m_native->minimize(id, false);
    if (w->ws > 0 && w->ws != activeWs()) focusWorkspace(QString::number(w->ws));
    m_native->focus(id);
}
void Wm::focusDirection(const QString &dir)
{
    const Win *c = win(m_focused);
    if (!c) { refocus(); return; }
    const QChar d = dir.isEmpty() ? u'l' : dir[0];
    Win *best = nullptr; double score = 1e18;
    for (Win *w : std::as_const(m_wins)) {
        if (w == c || w->ws != c->ws || w->minimized) continue;
        const QPointF v = w->rect.center() - c->rect.center();
        const double along = d == u'l' ? -v.x() : d == u'r' ? v.x() : d == u'u' ? -v.y() : v.y();
        const double off = d == u'l' || d == u'r' ? std::abs(v.y()) : std::abs(v.x());
        if (along > 1 && along + off * 2 < score) { score = along + off * 2; best = w; }
    }
    if (best) focusWindow(best->id);
}
void Wm::swap(const QString &dir)
{
    const quintptr was = m_focused;
    Win *c = win(was);
    if (!c || c->floating) return;
    const QChar d = dir.isEmpty() ? u'l' : dir[0];
    auto &l = m_order[c->ws];
    const int at = l.indexOf(was), to = at + (d == u'l' || d == u'u' ? -1 : 1);
    if (to < 0 || to >= l.size()) return;
    l.swapItemsAt(at, to);
    arrange();
}
void Wm::closeWindow(quintptr id) { if (m_native && win(id)) m_native->close(id); }
void Wm::toggleFloat(quintptr id, const QString &)
{
    Win *w = win(id);
    if (!w) return;
    w->floating = !w->floating;
    w->fullscreen = 0;
    if (w->floating) {
        m_order[w->ws].removeAll(id);
        if (w->floatRect.isEmpty()) {
            const QRectF s = monitorOf(w->ws)->screen->screen->geometry();
            w->floatRect = QRectF(0, 0, s.width() * 0.6, s.height() * 0.65);
            w->floatRect.moveCenter(s.center());
        }
    } else {
        m_order[w->ws] << id;
    }
    sendEvent("changefloatingmode", QString::number(id, 16) + (w->floating ? ",1" : ",0"));
    arrange();
}
void Wm::setFullscreen(quintptr id, int mode, bool toggle)
{
    Win *w = win(id);
    if (!w) return;
    w->fullscreen = toggle && w->fullscreen == mode ? 0 : mode;
    if (HyprWorkspace *ws = workspace(w->ws)) { emit ws->hasFullscreenChanged(); emit ws->lastIpcObjectChanged(); }
    emit w->top->m_wl.fullscreenChanged();
    sendEvent("fullscreen", w->fullscreen ? "1" : "0");
    arrange();
}
void Wm::layoutMessage(const QString &msg)
{
    Win *c = win(m_focused);
    if (!c || c->floating) return;
    auto &l = m_order[c->ws];
    const int at = l.indexOf(c->id);
    if (msg.startsWith("move ")) {
        const int to = qBound(0, at + (msg.contains('-') ? -1 : 1), int(l.size()) - 1);
        focusWindow(l[to]);
    } else if (msg.startsWith("swapcol")) {
        swap(msg.endsWith("r") ? "r" : "l");
    } else if (msg.startsWith("colresize ")) {
        const QString v = msg.mid(10).trimmed();
        const double cur = c->width > 0 ? c->width : opt("scrolling:column_width", 0.5).toDouble();
        c->width = qBound(0.1, v.startsWith('+') || v.startsWith('-') ? cur + v.toDouble() : v.toDouble(), 1.0);
        arrange();
    } else if (msg.startsWith("swapwithmaster") && at > 0) {
        l.swapItemsAt(0, at);
        arrange();
    } else if (msg.startsWith("mfact ")) {
        double &f = m_mfact[c->ws];
        if (f <= 0) f = opt("master:mfact", 0.55).toDouble();
        const QString v = msg.mid(6).trimmed();
        f = qBound(0.05, v.startsWith('+') || v.startsWith('-') ? f + v.toDouble() : v.toDouble(), 0.95);
        arrange();
    }
}
quintptr Wm::selectWindow(const QString &spec) const
{
    if (spec.startsWith("address:")) {
        const quintptr id = spec.mid(8).toULongLong(nullptr, 16);
        return win(id) ? id : 0;
    }
    if (spec == "activewindow") return m_focused;
    const bool byTitle = spec.startsWith("title:");
    const QRegularExpression re(spec.mid(spec.indexOf(':') + 1));
    for (const Win *w : m_wins)
        if (re.match(byTitle ? w->title : w->cls).hasMatch()) return w->id;
    return 0;
}
quintptr Wm::windowOf(QObject *o)
{
    if (auto *t = qobject_cast<Toplevel *>(o)) return t->id;
    if (auto *t = qobject_cast<HyprToplevel *>(o)) return t->id;
    return 0;
}

// ── Layouts ─────────────────────────────────────────────────────────────────
QList<Win *> Wm::tiled(int ws) const
{
    QList<Win *> l;
    for (quintptr id : m_order.value(ws))
        if (Win *w = win(id); w && !w->minimized && !w->floating) l << w;
    return l;
}
// Tiles, before gaps: what each window's cell of the work area is.
QList<QPair<Win *, QRectF>> Wm::tile(int ws, const QRectF &a)
{
    QList<QPair<Win *, QRectF>> out;
    const QList<Win *> l = tiled(ws);
    if (l.isEmpty()) return out;
    const QString layout = opt("general:layout", "dwindle").toString();
    if (layout == "master") {
        if (l.size() == 1) return {{l[0], a}};
        const double f = m_mfact.value(ws) > 0 ? m_mfact.value(ws) : opt("master:mfact", 0.55).toDouble();
        const double mw = a.width() * f, h = a.height() / (l.size() - 1);
        out << qMakePair(l[0], QRectF(a.x(), a.y(), mw, a.height()));
        for (int i = 1; i < l.size(); ++i)
            out << qMakePair(l[i], QRectF(a.x() + mw, a.y() + h * (i - 1), a.width() - mw, h));
    } else if (layout == "scrolling") {
        const double def = opt("scrolling:column_width", 0.5).toDouble();
        if (l.size() == 1 && opt("scrolling:fullscreen_on_one_column", false).toBool()) { m_scroll[ws] = 0; return {{l[0], a}}; }
        double total = 0, fx = 0, fw = 0;
        for (Win *w : l) {
            const double cw = a.width() * (w->width > 0 ? w->width : def);
            if (w->id == m_focused || (fw == 0 && w == l.first())) { fx = total; fw = cw; }
            total += cw;
        }
        // Scroll no further than it takes to have the focused column in view.
        double &s = m_scroll[ws];
        if (fx < s) s = fx;
        if (fx + fw > s + a.width()) s = fx + fw - a.width();
        s = total <= a.width() ? -(a.width() - total) / 2 : qBound(0.0, s, total - a.width());
        double x = a.x() - s;
        for (Win *w : l) {
            const double cw = a.width() * (w->width > 0 ? w->width : def);
            out << qMakePair(w, QRectF(x, a.y(), cw, a.height()));
            x += cw;
        }
    } else {
        QRectF r = a;
        for (int i = 0; i < l.size(); ++i) {
            if (i == l.size() - 1) { out << qMakePair(l[i], r); break; }
            if (r.width() >= r.height()) {
                out << qMakePair(l[i], QRectF(r.x(), r.y(), r.width() / 2, r.height()));
                r.setLeft(r.x() + r.width() / 2);
            } else {
                out << qMakePair(l[i], QRectF(r.x(), r.y(), r.width(), r.height() / 2));
                r.setTop(r.y() + r.height() / 2);
            }
        }
    }
    return out;
}
void Wm::arrange(bool animated)
{
    if (!m_native) return;
    m_arrange.stop();
    const double gin = opt("general:gaps_in", 5).toDouble(), gout = opt("general:gaps_out", 20).toDouble(), b = opt("general:border_size", 1).toDouble();
    for (QObject *mo : m_monitors.values()) {
        auto *m = static_cast<HyprMonitor *>(mo);
        if (!m->screen || !m->screen->screen) continue;
        const QRectF full = m->screen->screen->geometry();
        const Margins rs = PanelWindow::reserved(m->screen);
        const QRectF area = full.adjusted(rs.left, rs.top, -rs.right, -rs.bottom);
        const int mi = m_monitors.values().indexOf(m);
        for (QObject *wo : m_workspaces.values()) {
            auto *ws = static_cast<HyprWorkspace *>(wo);
            if (ws->mon != mi) continue;
            const bool visible = ws->id == m->active || ws->id == m->special;
            const QRectF work = ws->id == kSpecial ? area.adjusted(area.width() * 0.05, area.height() * 0.05, -area.width() * 0.05, -area.height() * 0.05) : area;
            QHash<Win *, QRectF> want;
            for (const auto &p : tile(ws->id, work)) {
                const QRectF &c = p.second;
                const auto edge = [](double x, double y) { return std::abs(x - y) < 0.5; };
                const bool scroll = opt("general:layout", "").toString() == "scrolling";
                const double l = edge(c.left(), work.left()) || (scroll && c.left() < work.left()) ? gout : gin, r = edge(c.right(), work.right()) || (scroll && c.right() > work.right()) ? gout : gin;
                const double t = edge(c.top(), work.top()) ? gout : gin, bt = edge(c.bottom(), work.bottom()) ? gout : gin;
                want.insert(p.first, c.adjusted(l + b, t + b, -r - b, -bt - b));
            }
            for (Win *w : std::as_const(m_wins)) {
                if (w->ws != ws->id) continue;
                if (w->minimized) { w->shown = false; continue; }
                QRectF r = want.value(w, w->floatRect.isEmpty() ? w->rect : w->floatRect);
                if (w->fullscreen == 2) r = full;
                else if (w->fullscreen == 1) r = area.adjusted(gout + b, gout + b, -gout - b, -gout - b);
                r = QRectF(qRound(r.x()), qRound(r.y()), qRound(r.width()), qRound(r.height()));
                const bool active = w->id == m_focused;
                const double alpha = w->exe.compare(QLatin1String("astral-control"), Qt::CaseInsensitive) == 0 ? 1 // it shows pictures of desktops: nothing should shine through
                         : w->fullscreen == 2 ? opt("decoration:fullscreen_opacity", 1).toDouble()
                    : active ? (w->opacityActive >= 0 ? w->opacityActive : opt("decoration:active_opacity", 1).toDouble())
                             : (w->opacityInactive >= 0 ? w->opacityInactive : opt("decoration:inactive_opacity", 1).toDouble());
                const bool show = visible || w->pinned;
                if (!w->shown && show && w->now.isEmpty()) {
                    // A new one slides in from the nearest edge ("slide 10%").
                    const Anim a = anim("windowsIn");
                    double part = 0;
                    if (const auto pc = QRegularExpression("(\\d+)%").match(a.style); pc.hasMatch()) part = pc.captured(1).toDouble() / 100;
                    w->now = r.translated(0, a.style.startsWith("slide") ? r.height() * part : 0);
                    w->alphaNow = 0;
                    w->rect = r;
                    w->shown = true;
                    w->applied = false;
                    animate(w, r, alpha, true, "windowsIn", !animated);
                    continue;
                }
                const bool wasShown = w->shown;
                w->rect = r;
                if (!show) {
                    if (!w->animating) { w->shown = false; if (wasShown || !w->applied) animate(w, r, alpha, false, "", true); }
                    continue;
                }
                w->shown = true;
                animate(w, r, alpha, true, w->now != r && std::abs(w->now.x() - r.x()) > 0 && w->alphaNow == 0 ? "workspacesIn" : "windowsMove", !animated);
            }
        }
    }
    decorate();
    for (QObject *o : m_workspaces.values()) emit static_cast<HyprWorkspace *>(o)->stateChanged();
}

// ── Motion ──────────────────────────────────────────────────────────────────
// A leaf not set takes its parent's, as in Hyprland's animation tree.
Wm::Anim Wm::anim(const QString &leaf) const
{
    static const QHash<QString, QString> parent = {
        {"windowsIn", "windows"}, {"windowsOut", "windows"}, {"windowsMove", "windows"}, {"windows", "global"}, {"workspacesIn", "workspaces"},
        {"workspacesOut", "workspaces"}, {"workspaces", "global"}, {"fadeIn", "fade"}, {"fadeOut", "fade"}, {"fadeSwitch", "fade"}, {"fade", "global"}, {"border", "global"}};
    QString l = leaf;
    while (!l.isEmpty()) {
        if (anims.contains(l)) return anims.value(l);
        l = parent.value(l);
    }
    return {true, 8, "default", {}, false};
}
double Wm::curve(const QString &name, double t) const
{
    if (name == "linear") return t;
    const QList<double> p = curves.value(name, curves.value("default"));
    if (p.size() < 4) return t;
    double lo = 0, hi = 1, u = t;
    const auto bez = [](double u, double a, double b) { return 3 * (1 - u) * (1 - u) * u * a + 3 * (1 - u) * u * u * b + u * u * u; };
    for (int i = 0; i < 24; ++i) { u = (lo + hi) / 2; (bez(u, p[0], p[2]) < t ? lo : hi) = u; }
    return bez(u, p[1], p[3]);
}
void Wm::animate(Win *w, const QRectF &to, double alpha, bool visible, const QString &leaf, bool jump)
{
    if (!visible && leaf.isEmpty()) { // straight away, out of sight
        w->animating = false;
        w->now = to;
        w->applied = true;
        m_native->place({{w->id, to, alpha, false}});
        return;
    }
    const Anim a = anim(leaf), f = anim(leaf.startsWith("workspaces") ? leaf : leaf == "windowsIn" ? "fadeIn" : "fadeSwitch");
    const bool on = opt("animations:enabled", true).toBool() && a.enabled && !jump;
    if (w->applied && w->now == to && w->alphaNow == alpha && !w->animating) return;
    if (w->animating && w->rect == to && w->alphaTo == alpha && visible) return;
    w->from = w->now.isEmpty() ? to : w->now;
    if (visible) w->rect = to;
    w->alphaFrom = w->alphaNow;
    w->alphaTo = alpha;
    w->posMs = on ? a.speed * 100 : 0;
    w->fadeMs = on ? f.speed * 100 : 0;
    w->posCurve = a.curve;
    w->fadeCurve = f.curve;
    w->animating = true;
    if (!visible) { w->shown = false; w->from = w->now; w->rect = w->rect; w->now = w->from; }
    w->t.start();
    w->top->setProperty("_to", to);
    w->top->setProperty("_hide", !visible);
    if (!m_frame.isActive()) m_frame.start();
}
void Wm::step()
{
    QList<Frame> frames;
    bool more = false;
    for (Win *w : std::as_const(m_wins)) {
        if (!w->animating) continue;
        const double ms = w->t.elapsed();
        const double p = w->posMs > 0 ? qMin(1.0, ms / w->posMs) : 1, q = w->fadeMs > 0 ? qMin(1.0, ms / w->fadeMs) : 1;
        const QRectF to = w->top->property("_to").toRectF();
        const bool hide = w->top->property("_hide").toBool();
        const double k = p >= 1 ? 1 : curve(w->posCurve, p), kf = q >= 1 ? 1 : curve(w->fadeCurve, q);
        // The size goes to its final value at once (an app relayouts once,
        // not sixty times); the position travels.
        w->now = QRectF(w->from.x() + (to.x() - w->from.x()) * k, w->from.y() + (to.y() - w->from.y()) * k, to.width(), to.height());
        w->alphaNow = w->alphaFrom + (w->alphaTo - w->alphaFrom) * kf;
        const bool done = p >= 1 && q >= 1;
        if (done) {
            w->animating = false;
            w->applied = true;
            w->now = hide ? w->rect : to;
        } else {
            more = true;
        }
        frames << Frame{w->id, w->now, w->alphaNow, !(done && hide)};
    }
    if (!frames.isEmpty()) {
        m_native->place(frames);
        decorate();
    }
    if (!more) {
        m_frame.stop();
        for (Win *w : std::as_const(m_wins)) emit w->top->lastIpcObjectChanged();
        for (QObject *o : m_workspaces.values()) emit static_cast<HyprWorkspace *>(o)->lastIpcObjectChanged();
    }
}

static QColor hyprColor(const QString &s)
{
    static const QRegularExpression rgba("rgba?\\(([0-9a-fA-F]{6})([0-9a-fA-F]{2})?\\)");
    if (const auto m = rgba.match(s); m.hasMatch()) {
        QColor c("#" + m.captured(1));
        c.setAlpha(m.captured(2).isEmpty() ? 255 : m.captured(2).toInt(nullptr, 16));
        return c;
    }
    return QColor(s);
}
void Wm::decorate()
{
    if (!m_native) return;
    const auto gradient = [this](const QString &key, double *angle) {
        const QVariant v = config.value(key);
        QList<QColor> l;
        for (const QVariant &c : v.toMap().value("colors").toList()) l << hyprColor(c.toString());
        if (l.isEmpty() && v.isValid()) l << hyprColor(v.toString());
        if (l.isEmpty()) l << QColor(Qt::white);
        *angle = v.toMap().value("angle", 0).toDouble();
        return l;
    };
    double aa = 0, ia = 0;
    const auto ac = gradient("general:col.active_border", &aa), ic = gradient("general:col.inactive_border", &ia);
    for (Win *w : std::as_const(m_wins)) {
        Decoration d;
        const bool parting = w->animating && w->top->property("_hide").toBool();
        d.visible = (w->shown || parting) && !w->minimized && w->fullscreen != 2 && w->alphaNow > 0.02;
        d.active = w->id == m_focused;
        d.border = opt("general:border_size", 2).toInt();
        d.rounding = w->fullscreen == 2 ? 0 : opt("decoration:rounding", 0).toDouble();
        d.colors = d.active ? ac : ic;
        d.angle = d.active ? aa : ia;
        d.shadow = opt("decoration:shadow:enabled", true).toBool();
        d.range = opt("decoration:shadow:range", 4).toInt();
        d.power = opt("decoration:shadow:render_power", 3).toInt();
        d.shadowColor = hyprColor(config.value(d.active || !config.contains("decoration:shadow:color_inactive") ? "decoration:shadow:color" : "decoration:shadow:color_inactive", "rgba(1a1a1aee)").toString());
        m_native->decorate(w->id, w->now, d);
    }
}
void Wm::reservedChanged() { if (m_started) m_arrange.start(); }

// The theme's screen shader. Windows won't run one over the whole screen, but
// this one is a colour matrix, a vignette and a tint of the darks, and those
// have exact counterparts (wm_win.cpp, and the wallpaper's own layer).
void Wm::applyScreen()
{
    if (!m_native) return;
    const QString file = paths::toNative(opt("decoration:screen_shader", "").toString());
    double strength = 0;
    QColor a, b;
    QFile f(file);
    if (!file.isEmpty() && f.open(QIODevice::ReadOnly)) {
        const QString src = QString::fromUtf8(f.readAll());
        const auto num = QRegularExpression("float strength = ([0-9.]+)").match(src);
        strength = num.hasMatch() ? num.captured(1).toDouble() : 1;
        const auto vec = [&src](const char *n) {
            const auto m = QRegularExpression(QStringLiteral("vec3 %1 = vec3\\(([0-9.]+), ([0-9.]+), ([0-9.]+)\\)").arg(n)).match(src);
            return m.hasMatch() ? QColor::fromRgbF(m.captured(1).toDouble(), m.captured(2).toDouble(), m.captured(3).toDouble()) : QColor();
        };
        a = vec("accent");
        b = vec("accent2");
    }
    m_native->screenEffect(strength, a, b);
}

// ── What the shell reads ────────────────────────────────────────────────────
void Wm::syncModels()
{
    for (QObject *o : m_workspaces.values()) {
        auto *ws = static_cast<HyprWorkspace *>(o);
        QList<QObject *> l;
        for (QObject *t : m_toplevels.values()) {
            const Win *w = win(static_cast<HyprToplevel *>(t)->id);
            if (w && w->ws == ws->id) l << t;
        }
        ws->toplevels()->setAll(l);
        emit ws->lastIpcObjectChanged();
        emit ws->stateChanged();
    }
    for (Win *w : std::as_const(m_wins)) { emit w->top->workspaceChanged(); emit w->top->lastIpcObjectChanged(); }
}
void Wm::refreshWorkspaces() { syncModels(); }
void Wm::refreshToplevels() { for (Win *w : std::as_const(m_wins)) emit w->top->lastIpcObjectChanged(); }
void Wm::sendEvent(const QString &name, const QString &data)
{
    HyprlandEvent e;
    e.name = name;
    e.data = data;
    QQmlEngine::setObjectOwnership(&e, QQmlEngine::CppOwnership);
    emit rawEvent(&e);
}
QStringList HyprlandEvent::parse(int n) const
{
    QStringList out; QString rest = data;
    while (out.size() < n - 1 && rest.contains(',')) { out << rest.section(',', 0, 0); rest = rest.section(',', 1); }
    return out << rest;
}
void Wm::dispatch(const QString &req)
{
    const QStringList p = req.trimmed().split(' ', Qt::SkipEmptyParts);
    if (p.value(0) == "movecursor" && m_native) m_native->moveCursor(QPointF(p.value(1).toDouble(), p.value(2).toDouble()));
    else if (p.value(0) == "workspace") focusWorkspace(p.value(1));
    else if (p.value(0) == "focuswindow") focusWindow(selectWindow(p.value(1)));
    else if (p.value(0) == "closewindow") closeWindow(selectWindow(p.value(1)));
    else if (p.value(0) == "exec") execCommand(p.mid(1).join(' '));
}
QVariantMap Wm::describe(const Win *w) const
{
    int order = 0;
    for (const Win *o : m_wins) order += o->focusSerial > w->focusSerial;
    const QRectF r = w->rect;
    HyprWorkspace *ws = const_cast<Wm *>(this)->workspace(w->ws);
    return {{"address", "0x" + QString::number(w->id, 16)}, {"mapped", true}, {"hidden", w->minimized}, {"visible", w->shown},
        {"at", QVariantList{qRound(r.x()), qRound(r.y())}}, {"size", QVariantList{qRound(r.width()), qRound(r.height())}},
        {"workspace", QVariantMap{{"id", w->ws}, {"name", ws ? ws->name() : QString::number(w->ws)}}}, {"floating", w->floating},
        {"monitor", ws ? ws->mon : 0}, {"class", w->cls}, {"title", w->title}, {"initialClass", w->cls}, {"initialTitle", w->initialTitle},
        {"pid", w->pid}, {"xwayland", false}, {"pinned", w->pinned}, {"fullscreen", w->fullscreen}, {"fullscreenClient", w->fullscreen},
        {"grouped", QVariantList()}, {"tags", QVariantList()}, {"swallowing", "0x0"}, {"focusHistoryID", order}};
}
QJsonObject Wm::optionJson(const QString &name) const
{
    QString key = name;
    if (!config.contains(key) && key.contains(".col.")) key.replace(".col.", ":col.");
    static const QHash<QString, QVariant> defaults = {
        {"decoration:dim_inactive", false}, {"decoration:dim_strength", 0.5}, {"decoration:shadow:sharp", false}, {"animations:enabled", true},
        {"master:mfact", 0.55}, {"gestures:workspace_swipe_cancel_ratio", 0.5}, {"gestures:workspace_swipe_create_new", true},
        {"gestures:workspace_swipe_min_speed_to_force", 30}, {"decoration:screen_shader", ""}};
    const bool set = config.contains(key);
    const QVariant v = set ? config.value(key) : defaults.value(key);
    QJsonObject o{{"option", name}, {"set", set}};
    if (key.contains(":gaps_")) o["css"] = QStringLiteral("%1 %1 %1 %1").arg(v.toInt());
    else if (v.typeId() == QMetaType::Bool) o["bool"] = v.toBool();
    else if (v.typeId() == QMetaType::Double || QStringList{"active_opacity", "inactive_opacity", "fullscreen_opacity", "vibrancy", "dim_strength", "column_width", "mfact"}.contains(key.section(':', -1))) o["float"] = v.toDouble();
    else if (v.typeId() == QMetaType::Int) o["int"] = v.toInt();
    else if (v.typeId() == QMetaType::QVariantMap) o["gradient"] = "";
    else o["str"] = v.toString();
    return o;
}
static QString dump(const QJsonValue &v)
{
    return QString::fromUtf8(v.isArray() ? QJsonDocument(v.toArray()).toJson() : QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact));
}
QString Wm::request(const QStringList &in, bool *ok)
{
    bool dummy; if (!ok) ok = &dummy;
    *ok = true;
    QStringList a = in;
    a.removeAll("-j");
    const QString c = a.value(0);
    if (c == "eval" || c == "repl") {
        QString err;
        runLua(a.value(1), &err);
        *ok = err.isEmpty();
        return err.isEmpty() ? "ok" : err;
    }
    if (c == "dispatch") {
        QString err;
        const QString code = a.mid(1).join(' ');
        if (code.startsWith("hl.")) runLua("hl.dispatch(" + code + ")", &err);
        else dispatch(code);
        return err.isEmpty() ? "ok" : err;
    }
    if (c == "reload") {
        loadConfig();
        bindsTouched();
        applyScreen();
        arrange();
        QTimer::singleShot(0, this, [this] { sendEvent("configreloaded", {}); });
        return "ok";
    }
    if (c == "configerrors") return configError;
    if (c == "getoption") return dump(optionJson(a.value(1)));
    if (c == "clients") { QJsonArray l; for (const Win *w : std::as_const(m_wins)) l << QJsonObject::fromVariantMap(describe(w)); return dump(l); }
    if (c == "activewindow") { const Win *w = win(m_focused); return w ? dump(QJsonObject::fromVariantMap(describe(w))) : "{}"; }
    if (c == "workspaces") { QJsonArray l; for (QObject *o : m_workspaces.values()) l << QJsonObject::fromVariantMap(static_cast<HyprWorkspace *>(o)->ipc()); return dump(l); }
    if (c == "activeworkspace") return dump(QJsonObject::fromVariantMap(focusedWorkspace() ? focusedWorkspace()->ipc() : QVariantMap()));
    if (c == "monitors") { QJsonArray l; for (QObject *o : m_monitors.values()) l << QJsonObject::fromVariantMap(static_cast<HyprMonitor *>(o)->ipc()); return dump(l); }
    if (c == "layers") {
        QJsonObject out;
        for (QObject *o : m_monitors.values()) {
            auto *m = static_cast<HyprMonitor *>(o);
            QJsonObject levels;
            for (int l = 0; l < 4; ++l) {
                QJsonArray arr;
                for (const PanelWindow *p : PanelWindow::all())
                    if (p->isVisible() && int(p->layer) == l && p->screen() == m->screen)
                        arr << QJsonObject{{"address", "0x" + QString::number(quintptr(p), 16)}, {"x", p->window()->x()}, {"y", p->window()->y()}, {"w", p->width()}, {"h", p->height()}, {"namespace", p->ns}, {"alpha", 1}};
                levels[QString::number(l)] = arr;
            }
            out[m->name()] = QJsonObject{{"levels", levels}};
        }
        return dump(out);
    }
    if (c == "devices")
        return dump(QJsonObject{{"mice", QJsonArray()}, {"keyboards", QJsonArray{QJsonObject{{"name", "keyboard"}, {"main", true}, {"layout", "us"}, {"active_keymap", m_native ? m_native->keymap() : "English (US)"}, {"capsLock", m_native && m_native->capsLock()}, {"numLock", false}}}}});
    if (c == "animations") {
        QJsonArray l, b;
        for (auto it = anims.begin(); it != anims.end(); ++it) l << QJsonObject{{"name", it.key()}, {"overridden", it->set}, {"bezier", it->curve}, {"enabled", it->enabled}, {"speed", it->speed}, {"style", it->style}};
        for (const char *n : {"specialWorkspace", "windowsMove"}) if (!anims.contains(n)) l << QJsonObject{{"name", n}, {"overridden", false}, {"bezier", ""}, {"enabled", true}, {"speed", 0}, {"style", ""}};
        for (auto it = curves.begin(); it != curves.end(); ++it) b << QJsonObject{{"name", it.key()}, {"X0", (*it)[0]}, {"Y0", (*it)[1]}, {"X1", (*it)[2]}, {"Y1", (*it)[3]}};
        return dump(QJsonArray{l, b});
    }
    if (c == "binds") {
        QJsonArray l;
        for (const Bind &b : std::as_const(binds)) l << QJsonObject{{"key", b.keys}, {"submap", b.submap}, {"locked", b.key.locked}, {"release", b.key.release}, {"repeat", b.key.repeat}, {"description", b.desc}, {"dispatcher", b.what}};
        return dump(l);
    }
    if (c == "hyprsunset") {
        if (a.value(1) == "identity") m_temperature = 0;
        else if (a.value(1) == "temperature") m_temperature = a.value(2).toInt();
        if (m_native) m_native->colorTemperature(m_temperature);
        return "ok";
    }
    if (c == "cursorpos") { const QPointF p = m_native ? m_native->cursor() : QPointF(); return QStringLiteral("%1, %2").arg(qRound(p.x())).arg(qRound(p.y())); }
    if (c == "version") return "Hyprland 0.57.2 (Astral for Windows)";
    if (c == "notify" || c == "setcursor" || c == "keyword" || c == "switchxkblayout") return "ok";
    *ok = false;
    return "unknown request";
}

HyprWorkspace *HyprMonitor::activeWorkspace() const { return Wm::get()->workspace(active); }
bool HyprMonitor::focused() const { return Wm::get()->focusedMonitor() == this; }
QVariantMap HyprMonitor::ipc() const
{
    const Margins r = PanelWindow::reserved(screen);
    return {{"id", id}, {"name", name()}, {"description", name()}, {"width", width()}, {"height", height()}, {"x", x()}, {"y", y()}, {"scale", scale()},
        {"refreshRate", screen && screen->screen ? screen->screen->refreshRate() : 60}, {"focused", focused()}, {"transform", 0},
        {"activeWorkspace", QVariantMap{{"id", active}, {"name", QString::number(active)}}}, {"specialWorkspace", QVariantMap{{"id", special}, {"name", special ? "special:magic" : ""}}},
        {"reserved", QVariantList{r.left, r.top, r.right, r.bottom}}};
}
HyprMonitor *HyprWorkspace::monitor() const { return Wm::get()->monitorOf(id); }
bool HyprWorkspace::active() const { const HyprMonitor *m = monitor(); return m && (m->active == id || m->special == id); }
bool HyprWorkspace::focused() const { return Wm::get()->activeWs() == id; }
bool HyprWorkspace::hasFullscreen() const { for (const Win *w : Wm::get()->wins()) if (w->ws == id && w->fullscreen) return true; return false; }
void HyprWorkspace::activate() { Wm::get()->focusWorkspace(name()); }
QVariantMap HyprWorkspace::ipc() const
{
    int n = 0;
    for (const Win *w : Wm::get()->wins()) n += w->ws == id;
    const Win *l = Wm::get()->win(last);
    return {{"id", id}, {"name", name()}, {"monitor", monitor() ? monitor()->name() : QString()}, {"monitorID", mon}, {"windows", n}, {"hasfullscreen", hasFullscreen()},
        {"lastwindow", l ? "0x" + QString::number(last, 16) : "0x0"}, {"lastwindowtitle", l ? l->title : QString()}, {"tiledLayout", Wm::get()->opt("general:layout", "dwindle")}};
}
HyprToplevel::HyprToplevel(quintptr i, QObject *p) : QObject(p), id(i) { m_wl.id = i; QQmlEngine::setObjectOwnership(&m_wl, QQmlEngine::CppOwnership); }
QString HyprToplevel::title() const { const Win *w = Wm::get()->win(id); return w ? w->title : QString(); }
bool HyprToplevel::activated() const { return Wm::get()->focusedId() == id; }
QVariantMap HyprToplevel::ipc() const { const Win *w = Wm::get()->win(id); return w ? Wm::get()->describe(w) : QVariantMap(); }
HyprWorkspace *HyprToplevel::workspace() const { const Win *w = Wm::get()->win(id); return w ? Wm::get()->workspace(w->ws) : nullptr; }
HyprMonitor *HyprToplevel::monitor() const { const Win *w = Wm::get()->win(id); return w ? Wm::get()->monitorOf(w->ws) : nullptr; }
QString Toplevel::appId() const { const Win *w = Wm::get()->win(id); return w ? w->cls : QString(); }
QString Toplevel::title() const { const Win *w = Wm::get()->win(id); return w ? w->title : QString(); }
bool Toplevel::activated() const { return Wm::get()->focusedId() == id; }
bool Toplevel::minimized() const { const Win *w = Wm::get()->win(id); return w && w->minimized; }
bool Toplevel::fullscreen() const { const Win *w = Wm::get()->win(id); return w && w->fullscreen == 2; }
void Toplevel::setMinimized(bool) {}
void Toplevel::setFullscreen(bool f) { if (f != fullscreen()) Wm::get()->setFullscreen(id, 2); }
void Toplevel::activate() { Wm::get()->focusWindow(id); }
void Toplevel::close() { Wm::get()->closeWindow(id); }

ToplevelManager::ToplevelManager(QObject *p) : QObject(p)
{
    const auto sync = [this] {
        QList<QObject *> l;
        for (QObject *o : Wm::get()->toplevels()->values()) l << static_cast<HyprToplevel *>(o)->wayland();
        m_list.setAll(l);
    };
    connect(Wm::get()->toplevels(), &ObjectModel::valuesChanged, this, sync);
    connect(Wm::get(), &Wm::activeToplevelChanged, this, &ToplevelManager::activeToplevelChanged);
    sync();
}
Toplevel *ToplevelManager::active() const { HyprToplevel *t = Wm::get()->activeToplevel(); return t ? t->wayland() : nullptr; }

void registerWm()
{
    const char *h = "Quickshell.Hyprland", *w = "Quickshell.Wayland";
    qmlRegisterSingletonInstance(h, 1, 0, "Hyprland", Wm::get());
    qmlRegisterUncreatableType<HyprMonitor>(h, 1, 0, "HyprlandMonitor", "");
    qmlRegisterUncreatableType<HyprWorkspace>(h, 1, 0, "HyprlandWorkspace", "");
    qmlRegisterUncreatableType<HyprToplevel>(h, 1, 0, "HyprlandToplevel", "");
    qmlRegisterUncreatableType<HyprlandEvent>(h, 1, 0, "HyprlandEvent", "");
    qmlRegisterSingletonType<ToplevelManager>(w, 1, 0, "ToplevelManager", [](QQmlEngine *, QJSEngine *) -> QObject * { return new ToplevelManager; });
    qmlRegisterUncreatableType<Toplevel>(w, 1, 0, "Toplevel", "");
}
