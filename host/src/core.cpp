#include "core.h"
#include "icons.h"
#include "io.h"
#include "paths.h"
#include "platform.h"
#include <QClipboard>
#include <QDir>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonValue>
#include <QProcess>
#include <QQmlContext>
#include <QQmlInfo>
#include <cmath>

QString g_shellDir;

// ── ObjectModel ─────────────────────────────────────────────────────────────
void ObjectModel::insert(QObject *o, int at)
{
    if (!o || m_items.contains(o))
        return;
    if (at < 0 || at > m_items.size())
        at = m_items.size();
    beginInsertRows({}, at, at);
    m_items.insert(at, o);
    endInsertRows();
    emit valuesChanged();
}
void ObjectModel::remove(QObject *o)
{
    const int at = m_items.indexOf(o);
    if (at < 0)
        return;
    beginRemoveRows({}, at, at);
    m_items.removeAt(at);
    endRemoveRows();
    emit valuesChanged();
}
void ObjectModel::setAll(const QList<QObject *> &items)
{
    if (items == m_items)
        return;
    beginResetModel();
    m_items = items;
    endResetModel();
    emit valuesChanged();
}

// ── Screens ─────────────────────────────────────────────────────────────────
static QHash<QScreen *, ShellScreen *> &screenMap() { static QHash<QScreen *, ShellScreen *> m; return m; }

ShellScreen::ShellScreen(QScreen *s, QObject *parent) : QObject(parent), screen(s)
{
    // The shell keys its settings by output name; the laptop's own panel
    // keeps the name it has on Linux.
    static int externals = 0;
    m_name = s == QGuiApplication::primaryScreen() ? QStringLiteral("eDP-1") : QStringLiteral("DP-%1").arg(++externals);
    connect(s, &QScreen::geometryChanged, this, &ShellScreen::geometryChanged);
}
ShellScreen *ShellScreen::of(QScreen *s)
{
    if (!s)
        return nullptr;
    auto &e = screenMap()[s];
    if (!e) {
        e = new ShellScreen(s, qApp);
        QQmlEngine::setObjectOwnership(e, QQmlEngine::CppOwnership);
        QObject::connect(s, &QObject::destroyed, e, [s, e] { e->screen = nullptr; screenMap().remove(s); });
    }
    return e;
}
QList<ShellScreen *> ShellScreen::all()
{
    QList<ShellScreen *> l;
    for (QScreen *s : QGuiApplication::screens())
        if (!s->geometry().isEmpty())
            l << of(s);
    return l;
}
QRect ShellScreen::nativeGeometry() const
{
    const QRect g = screen->geometry();
    const qreal r = screen->devicePixelRatio();
    return QRect(g.topLeft(), QSize(qRound(g.width() * r), qRound(g.height() * r)));
}

// ── Variants ────────────────────────────────────────────────────────────────
static QVariantList toList(const QVariant &v)
{
    if (v.metaType() == QMetaType::fromType<QJSValue>()) {
        const QJSValue j = v.value<QJSValue>();
        QVariantList out;
        if (j.isArray() || j.hasProperty("length")) {
            const int n = j.property("length").toInt();
            for (int i = 0; i < n; ++i)
                out << j.property(i).toVariant();
        }
        return out;
    }
    if (v.canConvert<QList<ShellScreen *>>()) {
        QVariantList out;
        for (auto *s : v.value<QList<ShellScreen *>>())
            out << QVariant::fromValue(s);
        return out;
    }
    if (v.canConvert<QVariantList>())
        return v.toList();
    return {};
}
void Variants::setModel(const QVariant &m)
{
    m_model = toList(m);
    emit modelChanged();
    update();
}
QList<QObject *> Variants::instances() const
{
    QList<QObject *> l;
    for (const auto &p : m_instances)
        l << p.second;
    return l;
}
void Variants::update()
{
    if (!m_ready || !m_delegate)
        return;
    QList<QPair<QVariant, QObject *>> next;
    auto old = m_instances;
    for (const QVariant &v : std::as_const(m_model)) {
        int at = -1;
        for (int i = 0; i < old.size(); ++i)
            if (old[i].first == v) { at = i; break; }
        if (at >= 0) {
            next << old.takeAt(at);
            continue;
        }
        QQmlContext *ctx = m_delegate->creationContext();
        QObject *o = m_delegate->createWithInitialProperties({{"modelData", v}}, ctx ? ctx : qmlContext(this));
        if (!o) {
            qmlWarning(this) << m_delegate->errorString();
            continue;
        }
        o->setParent(this);
        next << qMakePair(v, o);
    }
    for (const auto &p : old)
        p.second->deleteLater();
    m_instances = next;
    emit instancesChanged();
}

// ── LazyLoader ──────────────────────────────────────────────────────────────
void LazyLoader::setActive(bool a)
{
    if (a == m_active)
        return;
    m_active = a;
    emit activeChanged();
    update();
}
void LazyLoader::setSource(const QString &s)
{
    m_source = s;
    if (qmlEngine(this) && !s.isEmpty())
        m_component = new QQmlComponent(qmlEngine(this), qmlContext(this)->resolvedUrl(QUrl(s)), this);
    emit sourceChanged();
    update();
}
void LazyLoader::update()
{
    if (!m_ready)
        return;
    if (m_active && !m_item && m_component) {
        QQmlContext *ctx = m_component->creationContext();
        QObject *o = m_component->create(ctx ? ctx : qmlContext(this));
        if (!o) {
            qmlWarning(this) << m_component->errorString();
            return;
        }
        o->setParent(this);
        m_item = o;
        emit itemChanged();
    } else if (!m_active && m_item) {
        QObject *o = m_item;
        m_item = nullptr;
        emit itemChanged();
        o->deleteLater();
    }
}

// ── Region ──────────────────────────────────────────────────────────────────
void Region::setItem(QQuickItem *i)
{
    if (i == m_item)
        return;
    if (m_item)
        m_item->disconnect(this);
    m_item = i;
    if (i) {
        connect(i, &QQuickItem::xChanged, this, &Region::changed);
        connect(i, &QQuickItem::yChanged, this, &Region::changed);
        connect(i, &QQuickItem::widthChanged, this, &Region::changed);
        connect(i, &QQuickItem::heightChanged, this, &Region::changed);
        connect(i, &QQuickItem::visibleChanged, this, &Region::changed);
        connect(i, &QObject::destroyed, this, &Region::changed);
    }
    emit itemChanged();
    emit changed();
}
QQmlListProperty<Region> Region::regions()
{
    return QQmlListProperty<Region>(this, nullptr,
        [](QQmlListProperty<Region> *p, Region *r) {
            auto *self = static_cast<Region *>(p->object);
            self->m_regions << r;
            connect(r, &Region::changed, self, &Region::changed);
            connect(r, &QObject::destroyed, self, [self, r] { self->m_regions.removeAll(r); emit self->changed(); });
            emit self->changed();
        },
        [](QQmlListProperty<Region> *p) { return qsizetype(static_cast<Region *>(p->object)->m_regions.size()); },
        [](QQmlListProperty<Region> *p, qsizetype i) { return static_cast<Region *>(p->object)->m_regions.at(i); },
        [](QQmlListProperty<Region> *p) { auto *s = static_cast<Region *>(p->object); s->m_regions.clear(); emit s->changed(); });
}
QRegion Region::build() const
{
    QRect r(m_x, m_y, m_w, m_h);
    if (m_item) {
        const QRectF f = m_item->mapRectToScene(QRectF(0, 0, m_item->width(), m_item->height()));
        r = QRectF(std::floor(f.x()), std::floor(f.y()), std::ceil(f.width()), std::ceil(f.height())).toRect();
    }
    QRegion region;
    if (!r.isEmpty())
        region = QRegion(r, m_shape == regionshape::Ellipse ? QRegion::Ellipse : QRegion::Rectangle);
    for (const Region *c : m_regions)
        region = c->applyTo(region);
    return region;
}
QRegion Region::applyTo(const QRegion &r) const
{
    const QRegion mine = build();
    switch (m_intersection) {
    case intersection::Subtract: return r.subtracted(mine);
    case intersection::Intersect: return r.intersected(mine);
    case intersection::Xor: return r.xored(mine);
    default: return r.united(mine);
    }
}

// ── ScriptModel ─────────────────────────────────────────────────────────────
QVariant ScriptModel::data(const QModelIndex &i, int) const
{
    if (!i.isValid() || i.row() >= m_items.size())
        return {};
    const QJSValue &v = m_items[i.row()];
    if (QObject *o = v.toQObject())
        return QVariant::fromValue(o);
    return v.isObject() ? QVariant::fromValue(v) : v.toVariant();
}
bool ScriptModel::same(const QJSValue &a, const QJSValue &b) const
{
    if (a.strictlyEquals(b))
        return true;
    if (a.toQObject() || b.toQObject())
        return a.toQObject() == b.toQObject();
    if (!a.isObject() || !b.isObject())
        return false;
    if (!m_prop.isEmpty())
        return a.property(m_prop).strictlyEquals(b.property(m_prop));
    if (m_mode == objectcomparison::Structure)
        return a.toVariant() == b.toVariant();
    return false;
}
void ScriptModel::setValues(const QJSValue &v)
{
    m_values = v;
    QList<QJSValue> next;
    const int n = v.isObject() ? v.property("length").toInt() : 0;
    next.reserve(n);
    for (int i = 0; i < n; ++i)
        next << v.property(i);

    // Keep the rows that stay, so their delegates do too.
    for (int i = m_items.size() - 1; i >= 0; --i) {
        bool stays = false;
        for (const QJSValue &x : std::as_const(next))
            if (same(m_items[i], x)) { stays = true; break; }
        if (!stays) {
            beginRemoveRows({}, i, i);
            m_items.removeAt(i);
            endRemoveRows();
        }
    }
    for (int i = 0; i < next.size(); ++i) {
        if (i < m_items.size() && same(m_items[i], next[i])) {
            if (!m_items[i].strictlyEquals(next[i])) {
                m_items[i] = next[i];
                emit dataChanged(index(i), index(i));
            }
            continue;
        }
        int from = -1;
        for (int j = i + 1; j < m_items.size(); ++j)
            if (same(m_items[j], next[i])) { from = j; break; }
        if (from > 0) {
            beginMoveRows({}, from, from, {}, i);
            m_items.move(from, i);
            endMoveRows();
            m_items[i] = next[i];
        } else {
            beginInsertRows({}, i, i);
            m_items.insert(i, next[i]);
            endInsertRows();
        }
    }
    while (m_items.size() > next.size()) {
        beginRemoveRows({}, m_items.size() - 1, m_items.size() - 1);
        m_items.removeLast();
        endRemoveRows();
    }
    emit valuesChanged();
}

// ── SystemClock ─────────────────────────────────────────────────────────────
SystemClock::SystemClock(QObject *p) : QObject(p)
{
    m_timer.setSingleShot(true);
    m_timer.setTimerType(Qt::PreciseTimer);
    connect(&m_timer, &QTimer::timeout, this, &SystemClock::tick);
    tick();
}
void SystemClock::setEnabled(bool e)
{
    if (e == m_enabled)
        return;
    m_enabled = e;
    emit enabledChanged();
    if (e) tick(); else m_timer.stop();
}
void SystemClock::setPrecision(Enum p)
{
    if (p == m_precision)
        return;
    m_precision = p;
    emit precisionChanged();
    tick();
}
void SystemClock::tick()
{
    const QDateTime now = QDateTime::currentDateTime();
    QTime t = now.time();
    t = m_precision == Hours ? QTime(t.hour(), 0) : m_precision == Minutes ? QTime(t.hour(), t.minute()) : QTime(t.hour(), t.minute(), t.second());
    const QDateTime d(now.date(), t);
    if (d != m_date) {
        m_date = d;
        emit dateChanged();
    }
    if (m_enabled) {
        const qint64 unit = m_precision == Hours ? 3600000 : m_precision == Minutes ? 60000 : 1000;
        m_timer.start(int(qMin<qint64>(unit - now.time().msecsSinceStartOfDay() % unit + 2, 60000)));
    }
}

// ── Launching ───────────────────────────────────────────────────────────────
LaunchSpec launchSpec(const QJSValue &v)
{
    LaunchSpec s;
    QJSValue cmd = v;
    if (v.isObject() && !v.isArray() && v.hasProperty("command")) {
        cmd = v.property("command");
        s.environment = v.property("environment").toVariant().toMap();
        s.clearEnvironment = v.property("clearEnvironment").toBool();
        s.workingDirectory = v.property("workingDirectory").isString() ? v.property("workingDirectory").toString() : QString();
    }
    const int n = cmd.property("length").toInt();
    if (cmd.isString())
        s.command << cmd.toString();
    else
        for (int i = 0; i < n; ++i)
            s.command << cmd.property(i).toString();
    return s;
}
bool startDetached(const LaunchSpec &s)
{
    if (s.command.isEmpty())
        return false;
    QProcess p;
    QString program; QStringList args;
    resolveCommand(s.command, &program, &args);
    p.setProgram(program);
    p.setArguments(args);
    p.setProcessEnvironment(childEnvironment(s.environment, s.clearEnvironment));
    p.setWorkingDirectory(s.workingDirectory.isEmpty() ? paths::home() : paths::toNative(s.workingDirectory));
    p.setStandardOutputFile(QProcess::nullDevice());
    p.setStandardErrorFile(QProcess::nullDevice());
    hideConsole(p);
    const bool ok = p.startDetached();
    if (!ok)
        qWarning() << "couldn't start" << s.command << p.errorString();
    return ok;
}

void DesktopAction::execute() { startDetached({command, {}, false, {}}); }
void DesktopEntry::execute() { startDetached({command, {}, false, workingDirectory}); }

QObject *DesktopEntries::byId(const QString &id) const
{
    for (QObject *o : m_apps.values())
        if (static_cast<DesktopEntry *>(o)->id == id)
            return o;
    return nullptr;
}
QObject *DesktopEntries::heuristicLookup(const QString &name) const
{
    if (QObject *o = byId(name))
        return o;
    for (QObject *o : m_apps.values()) {
        auto *e = static_cast<DesktopEntry *>(o);
        if (!e->startupClass.compare(name, Qt::CaseInsensitive) || !e->name.compare(name, Qt::CaseInsensitive))
            return o;
    }
    return nullptr;
}

// ── Quickshell ──────────────────────────────────────────────────────────────
QuickshellGlobal::QuickshellGlobal(QObject *p) : QObject(p)
{
    connect(qGuiApp, &QGuiApplication::screenAdded, this, &QuickshellGlobal::screensChanged);
    connect(qGuiApp, &QGuiApplication::screenRemoved, this, &QuickshellGlobal::screensChanged, Qt::QueuedConnection);
    connect(QGuiApplication::clipboard(), &QClipboard::dataChanged, this, &QuickshellGlobal::clipboardTextChanged);
}
int QuickshellGlobal::processId() const { return int(QCoreApplication::applicationPid()); }
QString QuickshellGlobal::shellDir() const { return paths::toQml(g_shellDir); }
QString QuickshellGlobal::dataDir() const { return paths::toQml(paths::dataDir() + "/quickshell"); }
QString QuickshellGlobal::stateDir() const { return paths::toQml(paths::home() + "/.local/state/quickshell"); }
QString QuickshellGlobal::cacheDir() const { return paths::toQml(paths::cacheDir() + "/quickshell"); }
QString QuickshellGlobal::clipboard() const { return QGuiApplication::clipboard()->text(); }
void QuickshellGlobal::setClipboard(const QString &t) { QGuiApplication::clipboard()->setText(t); }
QString QuickshellGlobal::shellPath(const QString &p) const { return shellDir() + "/" + p; }

QVariant QuickshellGlobal::env(const QString &name) const
{
    static const QHash<QString, QString> own = {
        {"HOME", paths::qmlHome()},
        {"XDG_CONFIG_HOME", paths::qmlHome() + "/.config"},
        {"XDG_CACHE_HOME", paths::qmlHome() + "/.cache"},
        {"XDG_DATA_HOME", paths::qmlHome() + "/.local/share"},
        {"XDG_STATE_HOME", paths::qmlHome() + "/.local/state"},
        {"XDG_RUNTIME_DIR", paths::toQml(QDir::tempPath())},
        {"XDG_CURRENT_DESKTOP", "Hyprland"},
        {"HYPRLAND_INSTANCE_SIGNATURE", "astral"},
        {"USER", platform::userName()},
        {"LOGNAME", platform::userName()},
        {"TERMINAL", "kitty"},
    };
    if (own.contains(name))
        return own.value(name);
    return qEnvironmentVariableIsSet(name.toUtf8().constData()) ? QVariant(qEnvironmentVariable(name.toUtf8().constData())) : QVariant::fromValue(nullptr);
}
void QuickshellGlobal::execDetached(const QJSValue &what) { startDetached(launchSpec(what)); }

bool QuickshellGlobal::hasThemeIcon(const QString &name) const { return !icons::find(name, 48).isEmpty(); }
QString QuickshellGlobal::iconPath(const QString &name) const { return name.isEmpty() ? QString() : "image://icon/" + name; }
QString QuickshellGlobal::iconPath(const QString &name, bool check) const { return check && !hasThemeIcon(name) ? QString() : iconPath(name); }
QString QuickshellGlobal::iconPath(const QString &name, const QString &fallback) const { return hasThemeIcon(name) ? iconPath(name) : iconPath(fallback); }

void registerCore()
{
    const char *u = "Quickshell";
    qmlRegisterSingletonType<QuickshellGlobal>(u, 1, 0, "Quickshell", [](QQmlEngine *, QJSEngine *) -> QObject * { return new QuickshellGlobal; });
    qmlRegisterSingletonType<DesktopEntries>(u, 1, 0, "DesktopEntries", [](QQmlEngine *, QJSEngine *) -> QObject * { return new DesktopEntries; });
    qmlRegisterType<Scope>(u, 1, 0, "Scope");
    qmlRegisterType<ShellRoot>(u, 1, 0, "ShellRoot");
    qmlRegisterType<SingletonScope>(u, 1, 0, "Singleton");
    qmlRegisterType<Variants>(u, 1, 0, "Variants");
    qmlRegisterType<LazyLoader>(u, 1, 0, "LazyLoader");
    qmlRegisterType<Region>(u, 1, 0, "Region");
    qmlRegisterType<ScriptModel>(u, 1, 0, "ScriptModel");
    qmlRegisterType<SystemClock>(u, 1, 0, "SystemClock");
    qmlRegisterType<QsMenuOpener>(u, 1, 0, "QsMenuOpener");
    qmlRegisterUncreatableType<QsMenuEntry>(u, 1, 0, "QsMenuEntry", "");
    qmlRegisterUncreatableType<ObjectModel>(u, 1, 0, "ObjectModel", "");
    qmlRegisterUncreatableType<ShellScreen>(u, 1, 0, "ShellScreen", "");
    qmlRegisterUncreatableType<DesktopEntry>(u, 1, 0, "DesktopEntry", "");
    qmlRegisterUncreatableType<DesktopAction>(u, 1, 0, "DesktopAction", "");
    qmlRegisterUncreatableMetaObject(edges::staticMetaObject, u, 1, 0, "Edges", "");
    qmlRegisterUncreatableMetaObject(intersection::staticMetaObject, u, 1, 0, "Intersection", "");
    qmlRegisterUncreatableMetaObject(regionshape::staticMetaObject, u, 1, 0, "RegionShape", "");
    qmlRegisterUncreatableMetaObject(popupadjustment::staticMetaObject, u, 1, 0, "PopupAdjustment", "");
    qmlRegisterUncreatableMetaObject(objectcomparison::staticMetaObject, u, 1, 0, "ObjectComparison", "");
}
