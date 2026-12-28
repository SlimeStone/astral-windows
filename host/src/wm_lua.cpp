// The `hl` table hyprland.lua and the shell's evals are written against.
#include "wm.h"
#include "paths.h"
#include <QColor>
extern "C" {
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"
}

static Wm *wm() { return Wm::get(); }
static QString str(lua_State *L, int i) { size_t n = 0; const char *s = luaL_tolstring(L, i, &n); const QString q = QString::fromUtf8(s, n); lua_pop(L, 1); return q; }
static QString field(lua_State *L, int t, const char *k, const QString &d = {})
{
    if (!lua_istable(L, t)) return d;
    t = lua_absindex(L, t);
    lua_getfield(L, t, k);
    const QString v = lua_isnil(L, -1) ? d : str(L, -1);
    lua_pop(L, 1);
    return v;
}
static bool has(lua_State *L, int t, const char *k)
{
    if (!lua_istable(L, t)) return false;
    lua_getfield(L, t, k);
    const bool h = !lua_isnil(L, -1);
    lua_pop(L, 1);
    return h;
}
static bool flag(lua_State *L, int t, const char *k)
{
    if (!lua_istable(L, t)) return false;
    lua_getfield(L, t, k);
    const bool h = lua_toboolean(L, -1);
    lua_pop(L, 1);
    return h;
}
static QVariant value(lua_State *L, int i)
{
    i = lua_absindex(L, i);
    switch (lua_type(L, i)) {
    case LUA_TBOOLEAN: return bool(lua_toboolean(L, i));
    case LUA_TNUMBER: return lua_isinteger(L, i) ? QVariant(int(lua_tointeger(L, i))) : QVariant(lua_tonumber(L, i));
    case LUA_TSTRING: return str(L, i);
    case LUA_TTABLE: {
        if (lua_rawlen(L, i) > 0) {
            QVariantList l;
            for (int n = 1; n <= int(lua_rawlen(L, i)); ++n) { lua_rawgeti(L, i, n); l << value(L, -1); lua_pop(L, 1); }
            return l;
        }
        QVariantMap m;
        lua_pushnil(L);
        while (lua_next(L, i)) {
            lua_pushvalue(L, -2);
            m.insert(str(L, -1), value(L, -2));
            lua_pop(L, 2);
        }
        return m;
    }
    default: return {};
    }
}

static void flatten(const QString &prefix, const QVariantMap &m)
{
    for (auto it = m.begin(); it != m.end(); ++it) {
        const QString key = prefix.isEmpty() ? it.key() : prefix + (prefix.endsWith(":col") ? "." : ":") + it.key();
        const QVariantMap sub = it.value().toMap();
        if (it.value().typeId() == QMetaType::QVariantMap && !sub.contains("colors") && !sub.contains("top"))
            flatten(key, sub);
        else
            wm()->config.insert(key, it.value());
    }
}
static int l_config(lua_State *L)
{
    luaL_checktype(L, 1, LUA_TTABLE);
    flatten({}, value(L, 1).toMap());
    wm()->configTouched();
    return 0;
}
static int l_noop(lua_State *) { return 0; }
static int l_curve(lua_State *L)
{
    const QVariantMap m = value(L, 2).toMap();
    QList<double> p;
    for (const QVariant &pt : m.value("points").toList())
        for (const QVariant &c : pt.toList()) p << c.toDouble();
    if (p.size() == 4) wm()->curves.insert(str(L, 1), p);
    return 0;
}
static int l_animation(lua_State *L)
{
    Wm::Anim a;
    a.set = true;
    a.enabled = !has(L, 1, "enabled") || flag(L, 1, "enabled");
    a.speed = field(L, 1, "speed", "1").toDouble();
    a.curve = field(L, 1, "bezier", "default");
    a.style = field(L, 1, "style");
    wm()->anims.insert(field(L, 1, "leaf"), a);
    return 0;
}

static const QHash<QString, uint> &keyNames()
{
    static const QHash<QString, uint> k = [] {
        QHash<QString, uint> h = {
            {"space", 0x20}, {"tab", 0x09}, {"return", 0x0D}, {"enter", 0x0D}, {"escape", 0x1B}, {"backspace", 0x08}, {"delete", 0x2E},
            {"insert", 0x2D}, {"home", 0x24}, {"end", 0x23}, {"prior", 0x21}, {"page_up", 0x21}, {"next", 0x22}, {"page_down", 0x22},
            {"left", 0x25}, {"up", 0x26}, {"right", 0x27}, {"down", 0x28}, {"print", 0x2C}, {"pause", 0x13}, {"menu", 0x5D},
            {"period", 0xBE}, {"comma", 0xBC}, {"slash", 0xBF}, {"semicolon", 0xBA}, {"apostrophe", 0xDE}, {"grave", 0xC0},
            {"minus", 0xBD}, {"equal", 0xBB}, {"bracketleft", 0xDB}, {"bracketright", 0xDD}, {"backslash", 0xDC},
            {"super_l", 0x5B}, {"super_r", 0x5C}, {"alt_l", 0xA4}, {"control_l", 0xA2}, {"shift_l", 0xA0},
            {"xf86audioraisevolume", 0xAF}, {"xf86audiolowervolume", 0xAE}, {"xf86audiomute", 0xAD}, {"xf86audionext", 0xB0},
            {"xf86audioprev", 0xB1}, {"xf86audiostop", 0xB2}, {"xf86audioplay", 0xB3}, {"xf86audiopause", 0xB3},
            // Brightness keys are handled by the firmware on Windows; the
            // shell sees the new level and shows its OSD.
        };
        for (int i = 1; i <= 24; ++i) h.insert(QStringLiteral("f%1").arg(i), 0x6F + i);
        for (char c = 'a'; c <= 'z'; ++c) h.insert(QString(QChar(c)), c - 32);
        for (char c = '0'; c <= '9'; ++c) h.insert(QString(QChar(c)), c);
        return h;
    }();
    return k;
}
static bool parseKeys(const QString &keys, HotKey *out)
{
    for (const QString &part : keys.split('+')) {
        const QString p = part.trimmed().toLower();
        if (p == "super" || p == "mod4" || p == "win") out->mods |= 1;
        else if (p == "alt" || p == "mod1") out->mods |= 2;
        else if (p == "ctrl" || p == "control") out->mods |= 4;
        else if (p == "shift") out->mods |= 8;
        else if (p == "mouse_down") out->mouse = 1;
        else if (p == "mouse_up") out->mouse = 2;
        else if (p == "mouse:272") out->mouse = 3;
        else if (p == "mouse:273") out->mouse = 4;
        else if (keyNames().contains(p)) out->vk = keyNames().value(p);
        else return false;
    }
    return out->vk || out->mouse;
}
static int s_nextId = 1;
static int bind_remove(lua_State *L)
{
    lua_getfield(L, 1, "id");
    const int id = lua_tointeger(L, -1);
    wm()->binds.removeIf([id](const Wm::Bind &b) { return b.key.id == id; });
    wm()->bindsTouched();
    return 0;
}
static int l_bind(lua_State *L)
{
    Wm::Bind b;
    b.keys = str(L, 1);
    b.submap = wm()->submap.startsWith("\1") ? wm()->submap.mid(1) : QString();
    b.key.id = s_nextId++;
    b.key.release = flag(L, 3, "release");
    b.key.repeat = flag(L, 3, "repeating");
    b.key.locked = flag(L, 3, "locked");
    b.key.consume = !flag(L, 3, "non_consuming");
    b.desc = field(L, 3, "description", field(L, 3, "desc"));
    const bool ok = parseKeys(b.keys, &b.key);
    // Super on its own: a press and release with nothing between.
    b.key.tap = b.key.release && (b.key.vk == 0x5B || b.key.vk == 0x5C);
    if (lua_istable(L, 2)) b.what = field(L, 2, "__dsp");
    lua_pushvalue(L, 2);
    b.ref = luaL_ref(L, LUA_REGISTRYINDEX);
    if (ok) {
        wm()->binds << b;
        wm()->bindsTouched();
    }
    lua_newtable(L);
    lua_pushinteger(L, b.key.id); lua_setfield(L, -2, "id");
    lua_pushcfunction(L, bind_remove); lua_setfield(L, -2, "remove");
    lua_pushcfunction(L, bind_remove); lua_setfield(L, -2, "unbind");
    return 1;
}
static int l_unbind(lua_State *L)
{
    HotKey k;
    if (!parseKeys(str(L, 1), &k)) return 0;
    wm()->binds.removeIf([&](const Wm::Bind &b) { return b.key.mods == k.mods && b.key.vk == k.vk && b.key.mouse == k.mouse; });
    wm()->bindsTouched();
    return 0;
}
static int l_submap(lua_State *L)
{
    const QString was = wm()->submap;
    wm()->submap = "\1" + str(L, 1);
    const int f = lua_gettop(L);
    lua_pushvalue(L, f);
    const int r = lua_pcall(L, 0, 0, 0);
    wm()->submap = was;
    return r == LUA_OK ? 0 : lua_error(L);
}
static int l_window_rule(lua_State *L)
{
    const QVariantMap m = value(L, 1).toMap();
    Wm::Rule r;
    QString cls = m.value("match").toMap().value("class").toString();
    if (cls.isEmpty()) return 0;
    r.cls = QRegularExpression(QRegularExpression::anchoredPattern(cls));
    if (m.contains("opacity")) {
        QStringList n;
        for (const QString &p : m.value("opacity").toString().split(' ', Qt::SkipEmptyParts)) if (p != "override") n << p;
        r.active = n.value(0, "1").toDouble();
        r.inactive = n.value(1, n.value(0, "1")).toDouble();
    }
    if (m.contains("float")) r.floating = m.value("float").toBool();
    if (m.contains("workspace")) r.ws = m.value("workspace").toInt();
    if (r.active >= 0 || r.floating >= 0 || r.ws) wm()->rules << r;
    return 0;
}
static int l_gesture(lua_State *L)
{
    if (field(L, 1, "fingers") != "3" || field(L, 1, "direction") != "horizontal") return 0;
    lua_getfield(L, 1, "action");
    if (wm()->swipeRef) { luaL_unref(L, LUA_REGISTRYINDEX, wm()->swipeRef); wm()->swipeRef = 0; }
    if (lua_istable(L, -1) || lua_isfunction(L, -1)) { wm()->swipeAction = "lua"; wm()->swipeRef = luaL_ref(L, LUA_REGISTRYINDEX); }
    else { wm()->swipeAction = str(L, -1); lua_pop(L, 1); }
    return 0;
}

// hl.dsp.*: each call makes a table { __dsp = "window.move", args = {…} } that
// hl.dispatch, a bind or a timer runs.
static int dsp_make(lua_State *L)
{
    lua_newtable(L);
    lua_pushvalue(L, lua_upvalueindex(1)); lua_setfield(L, -2, "__dsp");
    if (lua_gettop(L) > 1) { lua_pushvalue(L, 1); lua_setfield(L, -2, "args"); }
    return 1;
}
static void runDispatcher(lua_State *L, int i)
{
    i = lua_absindex(L, i);
    if (lua_isfunction(L, i)) {
        lua_pushvalue(L, i);
        if (lua_pcall(L, 0, 0, 0) != LUA_OK) { qWarning() << "bind:" << lua_tostring(L, -1); lua_pop(L, 1); }
        return;
    }
    if (!lua_istable(L, i)) return;
    const QString d = field(L, i, "__dsp");
    lua_getfield(L, i, "args");
    const QVariant v = value(L, -1);
    lua_pop(L, 1);
    const QVariantMap a = v.toMap();
    Wm *w = wm();
    const quintptr target = a.contains("window") ? w->selectWindow(a.value("window").toString()) : w->focusedId();
    if (a.contains("window") && !target) return;
    if (d == "exec_cmd") w->execCommand(v.toString());
    else if (d == "exit") QMetaObject::invokeMethod(qApp, "quit", Qt::QueuedConnection);
    else if (d == "focus") {
        if (a.contains("window")) w->focusWindow(target);
        else if (a.contains("workspace")) w->focusWorkspace(a.value("workspace").toString());
        else if (a.contains("direction")) w->focusDirection(a.value("direction").toString());
    }
    else if (d == "window.close" || d == "window.kill") w->closeWindow(target);
    else if (d == "window.float") w->toggleFloat(target, a.value("action", "toggle").toString());
    else if (d == "window.fullscreen") w->setFullscreen(target, a.value("mode").toString() == "maximized" ? 1 : 2);
    else if (d == "window.move") {
        if (a.contains("workspace")) w->moveToWorkspace(target, a.value("workspace").toString(), a.value("silent").toBool() || (a.contains("follow") && !a.value("follow").toBool()));
        else if (a.contains("direction")) w->swap(a.value("direction").toString());
    }
    else if (d == "window.swap") w->swap(a.value("direction").toString());
    else if (d == "window.pin") { if (Win *x = w->win(target)) x->pinned = !x->pinned; }
    else if (d == "workspace.toggle_special") w->toggleSpecial();
    else if (d == "layout") w->layoutMessage(v.toString());
    else if (d == "event") { const QString s = v.toString(); w->sendEvent("custom", s); }
    else if (d == "submap") w->setSubmap(v.toString());
    else if (d == "cursor.move") w->dispatch("movecursor " + a.value("x").toString() + " " + a.value("y").toString());
}
void runLuaRef(lua_State *L, int ref) { lua_rawgeti(L, LUA_REGISTRYINDEX, ref); runDispatcher(L, -1); lua_pop(L, 1); }

static int l_dispatch(lua_State *L) { runDispatcher(L, 1); return 0; }
static int l_exec(lua_State *L) { wm()->execCommand(str(L, 1)); return 0; }
static int l_on(lua_State *L)
{
    if (str(L, 1) == "hyprland.start") { lua_pushvalue(L, 2); lua_setfield(L, LUA_REGISTRYINDEX, "astral.start"); }
    lua_newtable(L);
    lua_pushcfunction(L, l_noop); lua_setfield(L, -2, "remove");
    return 1;
}
static int l_timer(lua_State *L)
{
    lua_pushvalue(L, 1);
    const int ref = luaL_ref(L, LUA_REGISTRYINDEX);
    const bool again = field(L, 2, "type") == "repeat";
    auto *t = new QTimer(wm());
    t->setSingleShot(!again);
    QObject::connect(t, &QTimer::timeout, t, [t, ref, again, gen = wm()->lua] {
        if (wm()->lua != gen) { t->deleteLater(); return; }
        runLuaRef(gen, ref);
        if (!again) { luaL_unref(gen, LUA_REGISTRYINDEX, ref); t->deleteLater(); }
    });
    t->start(field(L, 2, "timeout", "0").toInt());
    return 0;
}
static int l_active_ws(lua_State *L)
{
    lua_newtable(L);
    lua_pushinteger(L, wm()->activeWs()); lua_setfield(L, -2, "id");
    lua_pushstring(L, QString::number(wm()->activeWs()).toUtf8()); lua_setfield(L, -2, "name");
    return 1;
}
static int l_active_monitor(lua_State *L)
{
    lua_newtable(L);
    const HyprMonitor *m = wm()->focusedMonitor();
    lua_pushstring(L, m ? m->name().toUtf8().constData() : ""); lua_setfield(L, -2, "name");
    return 1;
}
static int l_layers(lua_State *L) { lua_newtable(L); lua_newtable(L); lua_pushboolean(L, 1); lua_setfield(L, -2, "mapped"); lua_rawseti(L, -2, 1); return 1; }
static int l_cursubmap(lua_State *L) { lua_pushstring(L, wm()->submap.toUtf8()); return 1; }
static int l_version(lua_State *L) { lua_pushstring(L, "0.57.2"); return 1; }

int openLuaApi(lua_State *L)
{
    luaL_openlibs(L);
    const QString dir = paths::home() + "/.config/hypr";
    lua_getglobal(L, "package");
    lua_pushstring(L, (dir + "/?.lua").toUtf8()); lua_setfield(L, -2, "path");
    lua_pushstring(L, ""); lua_setfield(L, -2, "cpath");
    lua_pop(L, 1);
    // $HOME as the config expects it
    lua_pushstring(L, paths::home().toUtf8()); lua_setglobal(L, "ASTRAL_HOME");
    luaL_dostring(L, "local g = os.getenv; os.getenv = function(n) if n == 'HOME' then return ASTRAL_HOME end return g(n) end");

    static const luaL_Reg fns[] = {
        {"config", l_config}, {"monitor", l_noop}, {"env", l_noop}, {"device", l_noop}, {"layer_rule", l_noop}, {"workspace_rule", l_noop}, {"permission", l_noop},
        {"curve", l_curve}, {"animation", l_animation}, {"bind", l_bind}, {"unbind", l_unbind}, {"define_submap", l_submap}, {"window_rule", l_window_rule},
        {"gesture", l_gesture}, {"dispatch", l_dispatch}, {"exec_cmd", l_exec}, {"on", l_on}, {"timer", l_timer}, {"get_active_workspace", l_active_ws},
        {"get_active_monitor", l_active_monitor}, {"get_layers", l_layers}, {"get_current_submap", l_cursubmap}, {"version", l_version}, {nullptr, nullptr}};
    luaL_newlib(L, fns);
    lua_newtable(L); // dsp
    static const char *top[] = {"exec_cmd", "exec_raw", "exit", "focus", "layout", "event", "submap", "dpms", "pass", "send_shortcut", "global", nullptr};
    for (const char **n = top; *n; ++n) { lua_pushstring(L, *n); lua_pushcclosure(L, dsp_make, 1); lua_setfield(L, -2, *n); }
    static const char *groups[][16] = {
        {"window", "close", "kill", "float", "fullscreen", "move", "resize", "drag", "swap", "pin", "center", "pseudo", "alter_zorder", "cycle_next", nullptr},
        {"workspace", "toggle_special", "move", "rename", nullptr}, {"cursor", "move", "move_to_corner", nullptr}, {"group", "toggle", "next", "prev", nullptr}};
    for (auto &g : groups) {
        lua_newtable(L);
        for (int i = 1; g[i]; ++i) {
            lua_pushstring(L, (std::string(g[0]) + "." + g[i]).c_str());
            lua_pushcclosure(L, dsp_make, 1);
            lua_setfield(L, -2, g[i]);
        }
        lua_setfield(L, -2, g[0]);
    }
    lua_setfield(L, -2, "dsp");
    lua_setglobal(L, "hl");
    return 0;
}
