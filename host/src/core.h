#pragma once
// The `Quickshell` module: the types the shell uses, with the same names,
// properties and behaviour as quickshell 0.3 on Linux.
#include <QAbstractListModel>
#include <QColor>
#include <QDateTime>
#include <QJSValue>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlListProperty>
#include <QQmlParserStatus>
#include <QQuickItem>
#include <QScreen>
#include <QTimer>
#include <QMetaEnum>
#include <QQuickImageProvider>

class ObjectModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(QList<QObject *> values READ values NOTIFY valuesChanged)
public:
    using QAbstractListModel::QAbstractListModel;
    int rowCount(const QModelIndex &p = {}) const override { return p.isValid() ? 0 : m_items.size(); }
    QVariant data(const QModelIndex &i, int) const override { return i.isValid() && i.row() < m_items.size() ? QVariant::fromValue(m_items[i.row()]) : QVariant(); }
    QHash<int, QByteArray> roleNames() const override { return {{Qt::UserRole, "modelData"}}; }
    QList<QObject *> values() const { return m_items; }
    Q_INVOKABLE int indexOf(QObject *o) const { return m_items.indexOf(o); }
    void insert(QObject *o, int at = -1);
    void remove(QObject *o);
    void setAll(const QList<QObject *> &items);
signals:
    void valuesChanged();
private:
    QList<QObject *> m_items;
};

class Margins {
    Q_GADGET
    Q_PROPERTY(int left MEMBER left)
    Q_PROPERTY(int right MEMBER right)
    Q_PROPERTY(int top MEMBER top)
    Q_PROPERTY(int bottom MEMBER bottom)
public:
    int left = 0, right = 0, top = 0, bottom = 0;
    bool operator==(const Margins &) const = default;
};
class Anchors {
    Q_GADGET
    Q_PROPERTY(bool left MEMBER left)
    Q_PROPERTY(bool right MEMBER right)
    Q_PROPERTY(bool top MEMBER top)
    Q_PROPERTY(bool bottom MEMBER bottom)
public:
    bool left = false, right = false, top = false, bottom = false;
    bool operator==(const Anchors &) const = default;
};
class Box {
    Q_GADGET
    Q_PROPERTY(int x MEMBER x)
    Q_PROPERTY(int y MEMBER y)
    Q_PROPERTY(int w MEMBER w)
    Q_PROPERTY(int h MEMBER h)
    Q_PROPERTY(int width MEMBER w)
    Q_PROPERTY(int height MEMBER h)
public:
    int x = 0, y = 0, w = 0, h = 0;
    bool operator==(const Box &) const = default;
};
Q_DECLARE_METATYPE(Margins)
Q_DECLARE_METATYPE(Anchors)
Q_DECLARE_METATYPE(Box)

namespace edges { Q_NAMESPACE
enum Enum { None = 0, Top = 1, Left = 2, Right = 4, Bottom = 8 }; Q_ENUM_NS(Enum) }
namespace intersection { Q_NAMESPACE
enum Enum { Combine, Subtract, Intersect, Xor }; Q_ENUM_NS(Enum) }
namespace regionshape { Q_NAMESPACE
enum Enum { Rect, Ellipse }; Q_ENUM_NS(Enum) }
namespace popupadjustment { Q_NAMESPACE
enum Enum { None = 0, SlideX = 1, SlideY = 2, Slide = 3, FlipX = 4, FlipY = 8, Flip = 12, ResizeX = 16, ResizeY = 32, Resize = 48, All = 63 }; Q_ENUM_NS(Enum) }
namespace objectcomparison { Q_NAMESPACE
enum Enum { Identity, Structure }; Q_ENUM_NS(Enum) }

class ShellScreen : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString name READ name CONSTANT)
    Q_PROPERTY(QString model READ model CONSTANT)
    Q_PROPERTY(QString serialNumber READ serial CONSTANT)
    Q_PROPERTY(int x READ x NOTIFY geometryChanged)
    Q_PROPERTY(int y READ y NOTIFY geometryChanged)
    Q_PROPERTY(int width READ width NOTIFY geometryChanged)
    Q_PROPERTY(int height READ height NOTIFY geometryChanged)
    Q_PROPERTY(qreal devicePixelRatio READ dpr NOTIFY geometryChanged)
    Q_PROPERTY(qreal physicalPixelDensity READ ppd NOTIFY geometryChanged)
    Q_PROPERTY(qreal logicalPixelDensity READ lpd NOTIFY geometryChanged)
public:
    ShellScreen(QScreen *s, QObject *parent);
    QScreen *screen;
    QString name() const { return m_name; }
    QString model() const { return screen ? screen->model() : QString(); }
    QString serial() const { return screen ? screen->serialNumber() : QString(); }
    int x() const { return screen ? screen->geometry().x() : 0; }
    int y() const { return screen ? screen->geometry().y() : 0; }
    int width() const { return screen ? screen->geometry().width() : 0; }
    int height() const { return screen ? screen->geometry().height() : 0; }
    qreal dpr() const { return screen ? screen->devicePixelRatio() : 1; }
    qreal ppd() const { return screen ? screen->physicalDotsPerInch() / 25.4 : 4; }
    qreal lpd() const { return screen ? screen->logicalDotsPerInch() / 25.4 : 4; }
    QRect nativeGeometry() const;
    Q_INVOKABLE QString toString() const { return "ShellScreen(" + name() + ")"; }
    static QList<ShellScreen *> all();
    static ShellScreen *of(QScreen *s);
signals:
    void geometryChanged();
private:
    QString m_name;
};

class Scope : public QObject, public QQmlParserStatus {
    Q_OBJECT
    Q_INTERFACES(QQmlParserStatus)
    Q_PROPERTY(QQmlListProperty<QObject> children READ kids CONSTANT)
    Q_PROPERTY(QString reloadableId MEMBER m_id)
    Q_CLASSINFO("DefaultProperty", "children")
public:
    using QObject::QObject;
    QQmlListProperty<QObject> kids() { return {this, &m_kids}; }
    void classBegin() override {}
    void componentComplete() override {}
private:
    QList<QObject *> m_kids;
    QString m_id;
};
class ShellRoot : public Scope { Q_OBJECT public: using Scope::Scope; };
class SingletonScope : public Scope { Q_OBJECT public: using Scope::Scope; };

class Variants : public QObject, public QQmlParserStatus {
    Q_OBJECT
    Q_INTERFACES(QQmlParserStatus)
    Q_PROPERTY(QQmlComponent *delegate MEMBER m_delegate)
    Q_PROPERTY(QVariant model READ model WRITE setModel NOTIFY modelChanged)
    Q_PROPERTY(QList<QObject *> instances READ instances NOTIFY instancesChanged)
    Q_CLASSINFO("DefaultProperty", "delegate")
public:
    using QObject::QObject;
    QVariant model() const { return QVariant::fromValue(m_model); }
    void setModel(const QVariant &m);
    QList<QObject *> instances() const;
    void classBegin() override {}
    void componentComplete() override { m_ready = true; update(); }
signals:
    void modelChanged();
    void instancesChanged();
private:
    void update();
    QQmlComponent *m_delegate = nullptr;
    QVariantList m_model;
    QList<QPair<QVariant, QObject *>> m_instances;
    bool m_ready = false;
};

class LazyLoader : public QObject, public QQmlParserStatus {
    Q_OBJECT
    Q_INTERFACES(QQmlParserStatus)
    Q_PROPERTY(QObject *item READ item NOTIFY itemChanged)
    Q_PROPERTY(bool loading READ isLoading WRITE setLoading NOTIFY loadingChanged)
    Q_PROPERTY(bool active READ isActive WRITE setActive NOTIFY activeChanged)
    Q_PROPERTY(bool activeAsync READ isActive WRITE setActive NOTIFY activeChanged)
    Q_PROPERTY(QQmlComponent *component READ component WRITE setComponent NOTIFY componentChanged)
    Q_PROPERTY(QString source READ source WRITE setSource NOTIFY sourceChanged)
    Q_CLASSINFO("DefaultProperty", "component")
public:
    using QObject::QObject;
    QObject *item() const { return m_item; }
    bool isActive() const { return m_active; }
    bool isLoading() const { return false; }
    void setLoading(bool l) { if (l) setActive(true); }
    void setActive(bool a);
    QQmlComponent *component() const { return m_component; }
    void setComponent(QQmlComponent *c) { m_component = c; emit componentChanged(); update(); }
    QString source() const { return m_source; }
    void setSource(const QString &s);
    void classBegin() override {}
    void componentComplete() override { m_ready = true; update(); }
signals:
    void itemChanged(); void loadingChanged(); void activeChanged(); void componentChanged(); void sourceChanged();
private:
    void update();
    QPointer<QObject> m_item;
    QQmlComponent *m_component = nullptr;
    QString m_source;
    bool m_active = false, m_ready = false;
};

class Region : public QObject {
    Q_OBJECT
    Q_PROPERTY(regionshape::Enum shape MEMBER m_shape NOTIFY changed)
    Q_PROPERTY(intersection::Enum intersection MEMBER m_intersection NOTIFY changed)
    Q_PROPERTY(QQuickItem *item READ item WRITE setItem NOTIFY itemChanged)
    Q_PROPERTY(int x MEMBER m_x NOTIFY changed)
    Q_PROPERTY(int y MEMBER m_y NOTIFY changed)
    Q_PROPERTY(int width MEMBER m_w NOTIFY changed)
    Q_PROPERTY(int height MEMBER m_h NOTIFY changed)
    Q_PROPERTY(int radius MEMBER m_radius NOTIFY changed)
    Q_PROPERTY(QQmlListProperty<Region> regions READ regions)
    Q_CLASSINFO("DefaultProperty", "regions")
public:
    using QObject::QObject;
    QQuickItem *item() const { return m_item; }
    void setItem(QQuickItem *i);
    QQmlListProperty<Region> regions();
    QRegion build() const;               // this shape and what's inside it
    QRegion applyTo(const QRegion &r) const;
signals:
    void changed();
    void itemChanged();
private:
    regionshape::Enum m_shape = regionshape::Rect;
    intersection::Enum m_intersection = intersection::Combine;
    QPointer<QQuickItem> m_item;
    int m_x = 0, m_y = 0, m_w = 0, m_h = 0, m_radius = 0;
    QList<Region *> m_regions;
};

class ScriptModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(QJSValue values READ values WRITE setValues NOTIFY valuesChanged)
    Q_PROPERTY(QString objectProp MEMBER m_prop NOTIFY objectPropChanged)
    Q_PROPERTY(objectcomparison::Enum comparisonMode MEMBER m_mode NOTIFY comparisonModeChanged)
public:
    using QAbstractListModel::QAbstractListModel;
    int rowCount(const QModelIndex &p = {}) const override { return p.isValid() ? 0 : m_items.size(); }
    QVariant data(const QModelIndex &i, int) const override;
    QHash<int, QByteArray> roleNames() const override { return {{Qt::UserRole, "modelData"}}; }
    QJSValue values() const { return m_values; }
    void setValues(const QJSValue &v);
signals:
    void valuesChanged(); void objectPropChanged(); void comparisonModeChanged();
private:
    bool same(const QJSValue &a, const QJSValue &b) const;
    QJSValue m_values;
    QList<QJSValue> m_items;
    QString m_prop;
    objectcomparison::Enum m_mode = objectcomparison::Identity;
};

class SystemClock : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool enabled MEMBER m_enabled WRITE setEnabled NOTIFY enabledChanged)
    Q_PROPERTY(Enum precision READ precision WRITE setPrecision NOTIFY precisionChanged)
    Q_PROPERTY(QDateTime date READ date NOTIFY dateChanged)
    Q_PROPERTY(uint hours READ hours NOTIFY dateChanged)
    Q_PROPERTY(uint minutes READ minutes NOTIFY dateChanged)
    Q_PROPERTY(uint seconds READ seconds NOTIFY dateChanged)
public:
    enum Enum { Hours = 1, Minutes, Seconds }; Q_ENUM(Enum)
    explicit SystemClock(QObject *p = nullptr);
    void setEnabled(bool e);
    Enum precision() const { return m_precision; }
    void setPrecision(Enum p);
    QDateTime date() const { return m_date; }
    uint hours() const { return m_date.time().hour(); }
    uint minutes() const { return m_precision >= Minutes ? m_date.time().minute() : 0; }
    uint seconds() const { return m_precision >= Seconds ? m_date.time().second() : 0; }
signals:
    void enabledChanged(); void precisionChanged(); void dateChanged();
private:
    void tick();
    QTimer m_timer;
    QDateTime m_date;
    Enum m_precision = Seconds;
    bool m_enabled = true;
};

class DesktopAction : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString id MEMBER id CONSTANT)
    Q_PROPERTY(QString name MEMBER name CONSTANT)
    Q_PROPERTY(QString icon MEMBER icon CONSTANT)
    Q_PROPERTY(QString execString MEMBER exec CONSTANT)
    Q_PROPERTY(QStringList command MEMBER command CONSTANT)
public:
    using QObject::QObject;
    QString id, name, icon, exec; QStringList command;
    Q_INVOKABLE void execute();
};
class DesktopEntry : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString id MEMBER id CONSTANT)
    Q_PROPERTY(QString name MEMBER name CONSTANT)
    Q_PROPERTY(QString genericName MEMBER genericName CONSTANT)
    Q_PROPERTY(QString startupClass MEMBER startupClass CONSTANT)
    Q_PROPERTY(bool noDisplay MEMBER noDisplay CONSTANT)
    Q_PROPERTY(QString comment MEMBER comment CONSTANT)
    Q_PROPERTY(QString icon MEMBER icon CONSTANT)
    Q_PROPERTY(QString execString MEMBER exec CONSTANT)
    Q_PROPERTY(QStringList command MEMBER command CONSTANT)
    Q_PROPERTY(QString workingDirectory MEMBER workingDirectory CONSTANT)
    Q_PROPERTY(bool runInTerminal MEMBER terminal CONSTANT)
    Q_PROPERTY(QStringList categories MEMBER categories CONSTANT)
    Q_PROPERTY(QStringList keywords MEMBER keywords CONSTANT)
    Q_PROPERTY(QList<QObject *> actions MEMBER actions CONSTANT)
public:
    using QObject::QObject;
    QString id, name, genericName, startupClass, comment, icon, exec, workingDirectory;
    bool noDisplay = false, terminal = false;
    QStringList command, categories, keywords;
    QList<QObject *> actions;
    Q_INVOKABLE void execute();
};
class DesktopEntries : public QObject {
    Q_OBJECT
    Q_PROPERTY(ObjectModel *applications READ applications CONSTANT)
public:
    explicit DesktopEntries(QObject *p = nullptr);
    ObjectModel *applications() { return &m_apps; }
    Q_INVOKABLE QObject *byId(const QString &id) const;
    Q_INVOKABLE QObject *heuristicLookup(const QString &name) const;
    void rescan();
private:
    ObjectModel m_apps;
    QTimer m_rescan;
};

class QuickshellGlobal : public QObject {
    Q_OBJECT
    Q_PROPERTY(int processId READ processId CONSTANT)
    Q_PROPERTY(QList<ShellScreen *> screens READ screens NOTIFY screensChanged)
    Q_PROPERTY(QString shellDir READ shellDir CONSTANT)
    Q_PROPERTY(QString configDir READ shellDir CONSTANT)
    Q_PROPERTY(QString shellRoot READ shellDir CONSTANT)
    Q_PROPERTY(QString workingDirectory READ shellDir CONSTANT)
    Q_PROPERTY(bool watchFiles MEMBER m_watch NOTIFY watchFilesChanged)
    Q_PROPERTY(QString clipboardText READ clipboard WRITE setClipboard NOTIFY clipboardTextChanged)
    Q_PROPERTY(QString dataDir READ dataDir CONSTANT)
    Q_PROPERTY(QString stateDir READ stateDir CONSTANT)
    Q_PROPERTY(QString cacheDir READ cacheDir CONSTANT)
public:
    explicit QuickshellGlobal(QObject *p = nullptr);
    int processId() const;
    QList<ShellScreen *> screens() const { return ShellScreen::all(); }
    QString shellDir() const;
    QString dataDir() const; QString stateDir() const; QString cacheDir() const;
    QString clipboard() const; void setClipboard(const QString &t);
    Q_INVOKABLE QVariant env(const QString &name) const;
    Q_INVOKABLE void execDetached(const QJSValue &what);
    Q_INVOKABLE QString iconPath(const QString &name) const;
    Q_INVOKABLE QString iconPath(const QString &name, bool check) const;
    Q_INVOKABLE QString iconPath(const QString &name, const QString &fallback) const;
    Q_INVOKABLE bool hasThemeIcon(const QString &name) const;
    Q_INVOKABLE QString shellPath(const QString &p) const;
    Q_INVOKABLE QString configPath(const QString &p) const { return shellPath(p); }
    Q_INVOKABLE QString dataPath(const QString &p) const { return dataDir() + "/" + p; }
    Q_INVOKABLE QString statePath(const QString &p) const { return stateDir() + "/" + p; }
    Q_INVOKABLE QString cachePath(const QString &p) const { return cacheDir() + "/" + p; }
    Q_INVOKABLE void inhibitReloadPopup() {}
    Q_INVOKABLE void reload(bool) {}
signals:
    void screensChanged(); void watchFilesChanged(); void clipboardTextChanged();
    void lastWindowClosed(); void reloadCompleted(); void reloadFailed(const QString &errorString);
private:
    bool m_watch = false;
};

// Menus (the tray's): entries are plain objects, filled in by whoever owns them.
class QsMenuEntry : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool isSeparator MEMBER separator NOTIFY changed)
    Q_PROPERTY(bool enabled MEMBER enabled NOTIFY changed)
    Q_PROPERTY(QString text MEMBER text NOTIFY changed)
    Q_PROPERTY(QString icon MEMBER icon NOTIFY changed)
    Q_PROPERTY(int buttonType MEMBER buttonType NOTIFY changed)
    Q_PROPERTY(int checkState MEMBER checkState NOTIFY changed)
    Q_PROPERTY(bool hasChildren READ hasChildren NOTIFY changed)
public:
    using QObject::QObject;
    bool separator = false, enabled = true; QString text, icon; int buttonType = 0, checkState = 0;
    ObjectModel children;
    bool hasChildren() const { return children.rowCount() > 0; }
signals:
    void changed(); void triggered(); void opened(); void closed();
};
class QsMenuOpener : public QObject {
    Q_OBJECT
    Q_PROPERTY(QObject *menu READ menu WRITE setMenu NOTIFY menuChanged)
    Q_PROPERTY(ObjectModel *children READ kids NOTIFY childrenChanged)
public:
    using QObject::QObject;
    QObject *menu() const { return m_menu; }
    void setMenu(QObject *m) { if (m_menu == m) return; m_menu = m; emit menuChanged(); emit childrenChanged(); }
    ObjectModel *kids() { auto *e = qobject_cast<QsMenuEntry *>(m_menu); return e ? &e->children : &m_none; }
signals:
    void menuChanged(); void childrenChanged();
private:
    QPointer<QObject> m_menu;
    ObjectModel m_none;
};

struct LaunchSpec { QStringList command; QVariantMap environment; bool clearEnvironment = false; QString workingDirectory; };
LaunchSpec launchSpec(const QJSValue &v);
bool startDetached(const LaunchSpec &s);
extern QString g_shellDir; // native path of the running shell's folder
void registerCore();
