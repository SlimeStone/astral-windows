#pragma once
// The window manager: Hyprland's side of the desktop. It runs the same
// hyprland.lua (embedded Lua, an `hl` table with the API the config uses),
// tiles real windows, answers `hyprctl`, and feeds the Quickshell.Hyprland
// module. What touches the system is behind NativeWm (wm_win.cpp).
#include "core.h"
#include <QEasingCurve>
#include <QElapsedTimer>
#include <QJsonObject>
#include <QMap>
#include <QRegularExpression>
#include <functional>

struct lua_State;
class HyprMonitor; class HyprWorkspace; class HyprToplevel; class Toplevel;

struct Win {
    quintptr id = 0;
    QString title, cls, initialTitle, exe;
    uint pid = 0;
    int ws = 1;
    bool floating = false, minimized = false, pinned = false, resizable = true;
    int fullscreen = 0;
    QRectF floatRect;          // logical, screen coordinates
    QRectF rect;               // content box wanted (logical)
    double width = 0;          // scrolling: column width, 0 = default
    quint64 focusSerial = 0;
    double opacityActive = -1, opacityInactive = -1; // window rules
    HyprToplevel *top = nullptr;
    // animation
    QRectF now, from; double alphaNow = 1, alphaFrom = 1, alphaTo = 1;
    QElapsedTimer t; double posMs = 0, fadeMs = 0; QString posCurve, fadeCurve;
    bool animating = false, shown = false, applied = false;
};
struct Frame { quintptr id; QRectF rect; double alpha; bool visible; };
struct Decoration {
    bool visible = false; int border = 2; double rounding = 18; bool active = false;
    QList<QColor> colors; double angle = 45;
    bool shadow = true; int range = 30; int power = 3; QColor shadowColor;
    bool operator==(const Decoration &) const = default;
};
struct HotKey { uint mods = 0; uint vk = 0; int mouse = 0; bool release = false, repeat = false, locked = false, tap = false, consume = true; int id = 0; };

class NativeWm : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    static NativeWm *create(QObject *parent);
    virtual void start() {}
    virtual void stop() {}
    virtual void place(const QList<Frame> &) {}             // logical coordinates
    virtual void decorate(quintptr, const QRectF &, const Decoration &) {}
    virtual void focus(quintptr) {}
    virtual void close(quintptr) {}
    virtual void minimize(quintptr, bool) {}
    virtual void setHotKeys(const QList<HotKey> &) {}
    virtual void moveCursor(const QPointF &) {}
    virtual QPointF cursor() const { return {}; }
    virtual bool capsLock() const { return false; }
    virtual QString keymap() const { return "English (US)"; }
    virtual void screenEffect(double, const QColor &, const QColor &) {} // vignette and colour, 0 = off
    virtual void colorTemperature(int) {}                   // 0 = plain
    virtual void setTitlebars(bool) {}
signals:
    void opened(const Win &w);
    void gone(quintptr id);
    void renamed(quintptr id, const QString &title);
    void focused(quintptr id);
    void minimizeChanged(quintptr id, bool on);
    void userMoved(quintptr id, const QRectF &rect, bool done);
    void tileResized(quintptr id, double dx, double dy); // logical, by the pointer
    void fullscreenAsked(quintptr id, bool on);          // by the program itself
    void hovered(quintptr id);
    void hotKey(int id);
    void swipe(int phase, double dx); // 0 start, 1 update, 2 finish
    void layoutChanged();
};

class HyprlandEvent : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString name MEMBER name CONSTANT)
    Q_PROPERTY(QString data MEMBER data CONSTANT)
public:
    using QObject::QObject;
    QString name, data;
    Q_INVOKABLE QStringList parse(int n) const;
};
class HyprMonitor : public QObject {
    Q_OBJECT
    Q_PROPERTY(int id MEMBER id CONSTANT)
    Q_PROPERTY(QString name READ name CONSTANT)
    Q_PROPERTY(QString description READ name CONSTANT)
    Q_PROPERTY(int x READ x NOTIFY changed)
    Q_PROPERTY(int y READ y NOTIFY changed)
    Q_PROPERTY(int width READ width NOTIFY changed)
    Q_PROPERTY(int height READ height NOTIFY changed)
    Q_PROPERTY(qreal scale READ scale NOTIFY changed)
    Q_PROPERTY(QVariantMap lastIpcObject READ ipc NOTIFY changed)
    Q_PROPERTY(HyprWorkspace *activeWorkspace READ activeWorkspace NOTIFY activeWorkspaceChanged)
    Q_PROPERTY(bool focused READ focused NOTIFY focusedChanged)
public:
    using QObject::QObject;
    int id = 0; QPointer<ShellScreen> screen; int active = 1; int special = 0;
    QString name() const { return screen ? screen->name() : QString(); }
    int x() const { return screen ? screen->x() : 0; }
    int y() const { return screen ? screen->y() : 0; }
    int width() const { return screen ? screen->nativeGeometry().width() : 0; }
    int height() const { return screen ? screen->nativeGeometry().height() : 0; }
    qreal scale() const { return screen ? screen->dpr() : 1; }
    HyprWorkspace *activeWorkspace() const;
    bool focused() const;
    QVariantMap ipc() const;
signals:
    void changed(); void activeWorkspaceChanged(); void focusedChanged();
};
class HyprWorkspace : public QObject {
    Q_OBJECT
    Q_PROPERTY(int id MEMBER id CONSTANT)
    Q_PROPERTY(QString address READ name CONSTANT)
    Q_PROPERTY(QString name READ name CONSTANT)
    Q_PROPERTY(bool active READ active NOTIFY stateChanged)
    Q_PROPERTY(bool focused READ focused NOTIFY stateChanged)
    Q_PROPERTY(bool urgent READ urgent NOTIFY stateChanged)
    Q_PROPERTY(bool hasFullscreen READ hasFullscreen NOTIFY hasFullscreenChanged)
    Q_PROPERTY(QVariantMap lastIpcObject READ ipc NOTIFY lastIpcObjectChanged)
    Q_PROPERTY(HyprMonitor *monitor READ monitor NOTIFY stateChanged)
    Q_PROPERTY(ObjectModel *toplevels READ toplevels CONSTANT)
public:
    using QObject::QObject;
    int id = 1; int mon = 0; quintptr last = 0;
    QString name() const { return id < 0 ? "special:magic" : QString::number(id); }
    bool active() const; bool focused() const; bool urgent() const { return false; } bool hasFullscreen() const;
    QVariantMap ipc() const;
    HyprMonitor *monitor() const;
    ObjectModel *toplevels() { return &m_tops; }
    Q_INVOKABLE void activate();
signals:
    void stateChanged(); void hasFullscreenChanged(); void lastIpcObjectChanged();
private:
    ObjectModel m_tops;
};
class Toplevel : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString appId READ appId CONSTANT)
    Q_PROPERTY(QString title READ title NOTIFY titleChanged)
    Q_PROPERTY(bool activated READ activated NOTIFY activatedChanged)
    Q_PROPERTY(bool minimized READ minimized WRITE setMinimized NOTIFY minimizedChanged)
    Q_PROPERTY(bool maximized READ no CONSTANT)
    Q_PROPERTY(bool fullscreen READ fullscreen WRITE setFullscreen NOTIFY fullscreenChanged)
public:
    using QObject::QObject;
    quintptr id = 0;
    QString appId() const; QString title() const; bool activated() const; bool minimized() const; bool fullscreen() const; bool no() const { return false; }
    void setMinimized(bool m); void setFullscreen(bool f);
    Q_INVOKABLE void activate(); Q_INVOKABLE void close();
signals:
    void titleChanged(); void activatedChanged(); void minimizedChanged(); void fullscreenChanged(); void closed();
};
class HyprToplevel : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString address READ address CONSTANT)
    Q_PROPERTY(Toplevel *wayland READ wayland CONSTANT)
    Q_PROPERTY(QString title READ title NOTIFY titleChanged)
    Q_PROPERTY(bool activated READ activated NOTIFY activatedChanged)
    Q_PROPERTY(bool urgent READ urgent CONSTANT)
    Q_PROPERTY(QVariantMap lastIpcObject READ ipc NOTIFY lastIpcObjectChanged)
    Q_PROPERTY(HyprWorkspace *workspace READ workspace NOTIFY workspaceChanged)
    Q_PROPERTY(HyprMonitor *monitor READ monitor NOTIFY workspaceChanged)
public:
    explicit HyprToplevel(quintptr i, QObject *p);
    quintptr id; Toplevel m_wl;
    QString address() const { return QString::number(id, 16); }
    Toplevel *wayland() { return &m_wl; }
    QString title() const; bool activated() const; bool urgent() const { return false; }
    QVariantMap ipc() const; HyprWorkspace *workspace() const; HyprMonitor *monitor() const;
signals:
    void titleChanged(); void activatedChanged(); void lastIpcObjectChanged(); void workspaceChanged();
};

class Wm : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool usingLua READ yes CONSTANT)
    Q_PROPERTY(HyprMonitor *focusedMonitor READ focusedMonitor NOTIFY focusedMonitorChanged)
    Q_PROPERTY(HyprWorkspace *focusedWorkspace READ focusedWorkspace NOTIFY focusedWorkspaceChanged)
    Q_PROPERTY(HyprToplevel *activeToplevel READ activeToplevel NOTIFY activeToplevelChanged)
    Q_PROPERTY(ObjectModel *monitors READ monitors CONSTANT)
    Q_PROPERTY(ObjectModel *workspaces READ workspaces CONSTANT)
    Q_PROPERTY(ObjectModel *toplevels READ toplevels CONSTANT)
public:
    static Wm *get();
    void start();               // the shell instance: take the windows over
    void stop();                // give them back
    bool running() const { return m_native; }
    QString request(const QStringList &args, bool *ok = nullptr); // what hyprctl was asked
    void reservedChanged();
    void refocus();
    static quintptr windowOf(QObject *o);

    bool yes() const { return true; }
    HyprMonitor *focusedMonitor() const;
    HyprWorkspace *focusedWorkspace() const;
    HyprToplevel *activeToplevel() const;
    ObjectModel *monitors() { return &m_monitors; }
    ObjectModel *workspaces() { return &m_workspaces; }
    ObjectModel *toplevels() { return &m_toplevels; }
    Q_INVOKABLE void dispatch(const QString &request);
    Q_INVOKABLE HyprMonitor *monitorFor(ShellScreen *s) const;
    Q_INVOKABLE void refreshMonitors();
    Q_INVOKABLE void refreshWorkspaces();
    Q_INVOKABLE void refreshToplevels();

    Win *win(quintptr id) const { return m_wins.value(id); }
    const QHash<quintptr, Win *> &wins() const { return m_wins; }
    HyprWorkspace *workspace(int id, bool make = false);
    HyprMonitor *monitorOf(int ws);
    int activeWs() const;
    quintptr focusedId() const { return m_focused; }
    QVariantMap describe(const Win *w) const;

    // Actions (Lua's hl.dsp.*)
    void focusWindow(quintptr id);
    void focusWorkspace(const QString &spec);
    void moveToWorkspace(quintptr id, const QString &spec, bool silent);
    void focusDirection(const QString &dir);
    void closeWindow(quintptr id);
    void toggleFloat(quintptr id, const QString &action);
    void setFullscreen(quintptr id, int mode, bool toggle = true);
    void toggleSpecial();
    void layoutMessage(const QString &msg);
    void swap(const QString &dir);
    void sendEvent(const QString &name, const QString &data);
    void execCommand(const QString &cmd);
    void setSubmap(const QString &name);
    quintptr selectWindow(const QString &spec) const;

    // Config
    QVariantMap config;          // "general:layout" → value
    struct Anim { bool enabled = true; double speed = 1; QString curve, style; bool set = false; };
    QMap<QString, Anim> anims;
    QHash<QString, QList<double>> curves;
    struct Bind { HotKey key; QString keys, submap; int ref = 0; QString what, desc; };
    QList<Bind> binds;
    struct Rule { QRegularExpression cls; double active = -1, inactive = -1; int floating = -1; int ws = 0; };
    QList<Rule> rules;
    QString submap;
    QString configError;
    int swipeRef = 0; QString swipeAction;
    QVariant opt(const QString &k, const QVariant &d) const { return config.value(k, d); }
    void configTouched();
    void bindsTouched();
    lua_State *lua = nullptr;

signals:
    void rawEvent(HyprlandEvent *event);
    void focusedMonitorChanged(); void focusedWorkspaceChanged(); void activeToplevelChanged();

private:
    Wm();
    void loadConfig();
    void runLua(const QString &code, QString *error);
    void callRef(int ref, std::function<int(lua_State *)> args = {});
    void opened(const Win &w);
    void closed(quintptr id);
    void setFocused(quintptr id);
    void arrange(bool animate = true);
    QList<QPair<Win *, QRectF>> tile(int ws, const QRectF &area);
    QList<Win *> tiled(int ws) const;
    void animate(Win *w, const QRectF &to, double alpha, bool visible, const QString &leaf, bool jump);
    void step();
    void decorate();
    void changeWorkspace(HyprMonitor *m, int to);
    void dropEmpty();
    void syncModels();
    Anim anim(const QString &leaf) const;
    double curve(const QString &name, double t) const;
    int resolveWs(const QString &spec) const;
    void hotKey(int id);
    void swipe(int phase, double dx);
    QJsonObject optionJson(const QString &name) const;
    void applyScreen();

    NativeWm *m_native = nullptr;
    ObjectModel m_monitors, m_workspaces, m_toplevels;
    QHash<quintptr, Win *> m_wins;
    QMap<int, QList<quintptr>> m_order; // tiled windows, workspace by workspace
    quintptr m_focused = 0;
    int m_focusedMon = 0;
    quint64 m_serial = 0;
    QTimer m_frame, m_arrange;
    double m_swipe = 0;
    int m_prevWs = 1, m_temperature = 0;
    QHash<int, double> m_scroll, m_mfact;
    bool m_started = false;
};
class ToplevelManager : public QObject {
    Q_OBJECT
    Q_PROPERTY(ObjectModel *toplevels READ toplevels CONSTANT)
    Q_PROPERTY(Toplevel *activeToplevel READ active NOTIFY activeToplevelChanged)
public:
    explicit ToplevelManager(QObject *p = nullptr);
    ObjectModel *toplevels() { return &m_list; }
    Toplevel *active() const;
signals:
    void activeToplevelChanged();
private:
    ObjectModel m_list;
};
int openLuaApi(lua_State *L); // wm_lua.cpp
void registerWm();
