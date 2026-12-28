#include "io.h"
#include "core.h"
#include "paths.h"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMetaMethod>
#include <QQmlEngine>
#include <QQmlInfo>
#include <QSaveFile>
#include <QMetaProperty>
#include <QSet>
#include <QSettings>
#include <QStandardPaths>
#include <QTimeZone>
#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <signal.h>
#endif

// ── Commands ────────────────────────────────────────────────────────────────
// Where the shell says `python3`, `sh`, `nmcli`… Windows gets the stand-ins in
// bin/ (host/src/tools.cpp), BusyBox and the bundled Python. A script is run
// by the interpreter its first line names.
static QString findProgram(const QString &name)
{
#ifdef Q_OS_WIN
    const QString own = QCoreApplication::applicationDirPath() + "/bin";
    const QString base = QFileInfo(name).fileName();
    for (const QString &c : {own + "/" + base + ".exe", own + "/" + base})
        if (QFileInfo(c).isFile())
            return c;
#endif
    const QString p = QStandardPaths::findExecutable(name);
    return p.isEmpty() ? name : p;
}
void resolveCommand(const QStringList &command, QString *program, QStringList *args)
{
    QStringList words;
    for (const QString &w : command)
        words << paths::fixText(w.startsWith("file://") ? paths::toNative(w) : w);
#ifdef Q_OS_WIN
    const QFileInfo f(words[0]);
    if (f.isAbsolute() && f.isFile() && f.suffix().compare("exe", Qt::CaseInsensitive)) {
        QFile file(words[0]);
        if (file.open(QIODevice::ReadOnly)) {
            const QByteArray first = file.readLine(200);
            if (first.startsWith("#!"))
                words.prepend(first.contains("python") ? "python3" : "sh");
        }
    }
    if (words[0].startsWith("/usr/bin/") || words[0].startsWith("/bin/"))
        words[0] = words[0].section('/', -1);
    if (words[0] == "bash")
        words[0] = "sh";
    // Looking for the backlight, the CPU's sensor, the caps lock light: the
    // files FileView answers for (platform::virtualFile).
    if (words[0] == "sh" && words.size() > 2) {
        QString &script = words[2];
        if (script.contains("ls -d /sys/class/backlight")) script = "echo /sys/class/backlight/win; echo /sys/class/hwmon/hwmon0/temp1_input";
        else if (script.contains("::capslock/brightness")) script = "echo /sys/class/leds/input::capslock/brightness";
    }
    if (!QFileInfo(words[0]).isAbsolute() && !QFileInfo::exists(QCoreApplication::applicationDirPath() + "/bin/" + words[0] + ".exe")) {
        static const QSet<QString> applets = {"sh", "test", "mkdir", "touch", "mv", "rm", "cp", "chmod", "nice", "cat", "ls", "sed", "grep", "sleep", "echo", "date", "env", "find", "head", "tail", "sort", "wc", "tr", "cut", "awk", "basename", "dirname", "md5sum", "sha256sum", "true", "false", "printf", "timeout", "xargs", "stat", "uname", "unzip", "wget"};
        if (applets.contains(words[0])) words.prepend(QCoreApplication::applicationDirPath() + "/bin/busybox.exe");
        else if (words[0] == "python3" || words[0] == "python") words[0] = QCoreApplication::applicationDirPath() + "/python/python.exe";
    }
#endif
    *program = QFileInfo(words[0]).isAbsolute() && QFileInfo(words[0]).isFile() ? words[0] : findProgram(words[0]);
    *args = words.mid(1);
}
QProcessEnvironment childEnvironment(const QVariantMap &extra, bool clear)
{
    QProcessEnvironment e = clear ? QProcessEnvironment() : QProcessEnvironment::systemEnvironment();
#ifdef Q_OS_WIN
    const QString own = QCoreApplication::applicationDirPath();
    e.insert("HOME", paths::home());
    e.insert("PATH", QDir::toNativeSeparators(own + "/bin") + ";" + QDir::toNativeSeparators(own) + ";" + QProcessEnvironment::systemEnvironment().value("PATH"));
    e.insert("XDG_RUNTIME_DIR", QDir::fromNativeSeparators(QDir::tempPath()));
    e.insert("XDG_CURRENT_DESKTOP", "Hyprland");
    e.insert("HYPRLAND_INSTANCE_SIGNATURE", "astral");
    e.insert("PYTHONUTF8", "1");
    e.insert("BB_OVERRIDE_APPLETS", ";ln;readlink;df;pgrep;pkill;kill;killall;nice");
    e.insert("TZ_IANA", QString::fromUtf8(QTimeZone::systemTimeZoneId()));
#endif
    for (auto it = extra.begin(); it != extra.end(); ++it) {
        if (it.value().isNull() || !it.value().isValid())
            e.remove(it.key());
        else
            e.insert(it.key(), paths::fixText(it.value().toString()));
    }
    return e;
}
void hideConsole(QProcess &p)
{
#ifdef Q_OS_WIN
    p.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *a) { a->flags |= CREATE_NO_WINDOW; });
#else
    Q_UNUSED(p);
#endif
}

void SplitParser::feed(const QByteArray &d)
{
    if (m_marker.isEmpty()) {
        emit read(QString::fromUtf8(d));
        return;
    }
    m_buf += d;
    const QByteArray mark = m_marker.toUtf8();
    qsizetype at;
    while ((at = m_buf.indexOf(mark)) >= 0) {
        QByteArray line = m_buf.left(at);
        m_buf.remove(0, at + mark.size());
        if (mark == "\n" && line.endsWith('\r'))
            line.chop(1);
        emit read(QString::fromUtf8(line));
    }
}
void SplitParser::finish()
{
    if (!m_buf.isEmpty())
        emit read(QString::fromUtf8(m_buf));
    m_buf.clear();
}

// ── Process ─────────────────────────────────────────────────────────────────
Process::~Process()
{
    if (m_process) {
        m_process->disconnect(this);
        m_process->kill();
        QObject::connect(m_process, &QProcess::finished, m_process, &QObject::deleteLater);
        m_process->setParent(nullptr);
    }
}
void Process::setRunning(bool r)
{
    m_want = r;
    if (r)
        sync();
    else if (m_process) {
        m_restart = false;
#ifdef Q_OS_WIN
        m_process->kill(); // console programs have no window for terminate() to ask
#else
        m_process->terminate();
#endif
    }
}
void Process::setStdinEnabled(bool e)
{
    if (e == m_stdin)
        return;
    m_stdin = e;
    if (!e && m_process)
        m_process->closeWriteChannel();
    emit stdinEnabledChanged();
}
void Process::sync()
{
    if (!m_ready || !m_want || m_process)
        return;
    if (m_command.isEmpty()) {
        m_want = false;
        return;
    }
    QString program; QStringList args;
    resolveCommand(m_command, &program, &args);
    m_process = new QProcess(this);
    m_process->setProgram(program);
    m_process->setArguments(args);
    m_process->setProcessEnvironment(childEnvironment(m_env, m_clearEnv));
    m_process->setWorkingDirectory(m_cwd.isEmpty() ? g_shellDir : paths::toNative(m_cwd));
    hideConsole(*m_process);
    if (m_out) m_out->reset();
    if (m_err) m_err->reset();
    connect(m_process, &QProcess::readyReadStandardOutput, this, [this] {
        const QByteArray d = m_process->readAllStandardOutput();
        if (m_out) m_out->feed(d);
    });
    connect(m_process, &QProcess::readyReadStandardError, this, [this] {
        const QByteArray d = m_process->readAllStandardError();
        if (m_err) m_err->feed(d);
        else if (qEnvironmentVariableIsSet("ASTRAL_DEBUG")) qDebug().noquote() << m_command.value(0) << "stderr:" << d.trimmed();
    });
    connect(m_process, &QProcess::started, this, [this] {
        emit processIdChanged();
        if (!m_stdin)
            m_process->closeWriteChannel();
        emit started();
    });
    connect(m_process, &QProcess::finished, this, [this](int c, QProcess::ExitStatus s) { finished(c, s); });
    connect(m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart)
            return;
        qWarning().noquote() << "process failed to start:" << m_command.join(' ').left(160);
        finished(127, QProcess::CrashExit);
    }, Qt::QueuedConnection);
    emit runningChanged();
    m_process->start();
}
void Process::finished(int code, int status)
{
    if (!m_process)
        return;
    if (m_process->isOpen()) {
        const QByteArray o = m_process->readAllStandardOutput(), e = m_process->readAllStandardError();
        if (m_out && !o.isEmpty()) m_out->feed(o);
        if (m_err && !e.isEmpty()) m_err->feed(e);
    }
    QPointer<Process> guard(this);
    if (m_out) m_out->finish();
    if (guard && m_err) m_err->finish();
    if (!guard)
        return;
    m_want = m_restart;
    m_restart = false;
    emit exited(code, status);
    if (!guard)
        return;
    m_process->deleteLater();
    m_process = nullptr;
    emit processIdChanged();
    emit runningChanged();
    if (guard && m_want)
        sync();
}
void Process::exec(const QJSValue &what)
{
    const LaunchSpec s = launchSpec(what);
    m_command = s.command;
    emit commandChanged();
    if (what.isObject() && !what.isArray()) {
        m_env = s.environment;
        m_clearEnv = s.clearEnvironment;
        m_cwd = s.workingDirectory;
    }
    m_want = true;
    if (m_process) {
        if (m_process->state() == QProcess::NotRunning)
            return; // inside `exited`: finished() starts it
        m_restart = true;
        m_process->kill();
        return;
    }
    sync();
}
void Process::signal(int sig)
{
    if (!m_process)
        return;
#ifdef Q_OS_WIN
    if (sig == 2 || sig == 9 || sig == 15)
        m_process->kill();
#else
    ::kill(pid_t(m_process->processId()), sig);
#endif
}
void Process::write(const QString &d) { if (m_process) m_process->write(d.toUtf8()); }
void Process::startDetached() { ::startDetached({m_command, m_env, m_clearEnv, m_cwd}); }

// ── JsonAdapter ─────────────────────────────────────────────────────────────
void JsonObject::componentComplete()
{
    const QMetaObject *mo = metaObject();
    const QMetaMethod slot = JsonObject::staticMetaObject.method(JsonObject::staticMetaObject.indexOfSlot("onPropertyChanged()"));
    for (int i = JsonAdapter::staticMetaObject.propertyCount(); i < mo->propertyCount(); ++i) {
        const QMetaProperty p = mo->property(i);
        if (p.hasNotifySignal())
            connect(this, p.notifySignal(), this, slot);
        if (auto *o = qvariant_cast<QObject *>(p.read(this)))
            if (auto *j = qobject_cast<JsonObject *>(o))
                connect(j, &JsonObject::changed, this, &JsonObject::onPropertyChanged, Qt::UniqueConnection);
    }
}
void JsonObject::onPropertyChanged()
{
    if (m_loading)
        return;
    emit changed();
    if (auto *a = qobject_cast<JsonAdapter *>(this))
        emit a->adapterUpdated();
}
static QJsonValue toJson(const QVariant &v)
{
    if (v.metaType() == QMetaType::fromType<QJSValue>()) {
        const QJSValue j = v.value<QJSValue>();
        return j.isUndefined() ? QJsonValue() : toJson(j.toVariant());
    }
    if (auto *o = qvariant_cast<QObject *>(v))
        if (auto *j = qobject_cast<JsonObject *>(o))
            return j->save();
    if (v.typeId() == QMetaType::QVariantList) {
        QJsonArray a;
        for (const QVariant &x : v.toList()) a << toJson(x);
        return a;
    }
    if (v.typeId() == QMetaType::QVariantMap) {
        QJsonObject o;
        const QVariantMap m = v.toMap();
        for (auto it = m.begin(); it != m.end(); ++it) o.insert(it.key(), toJson(it.value()));
        return o;
    }
    return QJsonValue::fromVariant(v);
}
QJsonObject JsonObject::save() const
{
    QJsonObject o;
    const QMetaObject *mo = metaObject();
    for (int i = JsonAdapter::staticMetaObject.propertyCount(); i < mo->propertyCount(); ++i) {
        const QMetaProperty p = mo->property(i);
        o.insert(QString::fromUtf8(p.name()), toJson(p.read(this)));
    }
    return o;
}
void JsonObject::load(const QJsonObject &o)
{
    m_loading = true;
    const QMetaObject *mo = metaObject();
    QQmlEngine *engine = qmlEngine(this);
    for (int i = JsonAdapter::staticMetaObject.propertyCount(); i < mo->propertyCount(); ++i) {
        const QMetaProperty p = mo->property(i);
        const QString key = QString::fromUtf8(p.name());
        if (!o.contains(key))
            continue;
        const QJsonValue v = o.value(key);
        if (auto *child = qobject_cast<JsonObject *>(qvariant_cast<QObject *>(p.read(this)))) {
            if (v.isObject())
                child->load(v.toObject());
            continue;
        }
        if (toJson(p.read(this)) == v)
            continue;
        QVariant next = v.toVariant();
        if (p.metaType().id() == QMetaType::QVariant && engine && (v.isObject() || v.isArray()))
            next = QVariant::fromValue(engine->toScriptValue(next));
        else if (p.metaType().id() == QMetaType::QColor && v.isString())
            next = QColor(v.toString());
        if (!p.write(this, next)) {
            // list<string> and friends
            QVariant c = next;
            if (c.convert(p.metaType()))
                p.write(this, c);
        }
    }
    m_loading = false;
}

// ── FileView ────────────────────────────────────────────────────────────────
FileView::FileView(QObject *p) : QObject(p)
{
    m_loadTimer.setSingleShot(true);
    m_loadTimer.setInterval(0);
    connect(&m_loadTimer, &QTimer::timeout, this, &FileView::load);
    m_fsTimer.setSingleShot(true);
    m_fsTimer.setInterval(15);
    connect(&m_fsTimer, &QTimer::timeout, this, &FileView::onFs);
}
void FileView::componentComplete()
{
    m_ready = true;
    rewatch();
    if (m_preload && !m_native.isEmpty())
        reload();
}
void FileView::setPath(const QString &p)
{
    if (p == m_path)
        return;
    m_path = p;
    m_native = paths::toNative(p);
    m_loaded = false;
    m_data.clear();
    emit pathChanged();
    if (!m_ready)
        return;
    rewatch();
    if (m_preload && !m_native.isEmpty())
        reload();
}
void FileView::setWatching(bool w)
{
    if (w == m_watch)
        return;
    m_watch = w;
    emit watchChangesChanged();
    rewatch();
}
void FileView::setAdapter(JsonAdapter *a)
{
    if (m_adapter == a)
        return;
    if (m_adapter)
        m_adapter->disconnect(this);
    m_adapter = a;
    if (a)
        connect(a, &JsonAdapter::adapterUpdated, this, &FileView::adapterUpdated);
    emit adapterChanged();
}
static QPair<qint64, qint64> stamp(const QString &f)
{
    const QFileInfo i(f);
    return i.exists() ? qMakePair(i.lastModified().toMSecsSinceEpoch(), i.size()) : qMakePair(qint64(0), qint64(-1));
}
void FileView::rewatch()
{
    delete m_watcher;
    m_watcher = nullptr;
    if (!m_watch || !m_ready || m_native.isEmpty())
        return;
    if (paths::isVirtual(m_native)) {
        poll();
        return;
    }
    m_watcher = new QFileSystemWatcher(this);
    const QFileInfo f(m_native);
    if (f.exists())
        m_watcher->addPath(m_native);
    if (QFileInfo(f.path()).isDir())
        m_watcher->addPath(f.path());
    std::tie(m_stampTime, m_stampSize) = stamp(m_native);
    connect(m_watcher, &QFileSystemWatcher::fileChanged, this, [this] { m_fsTimer.start(); });
    connect(m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] { m_fsTimer.start(); });
}
// Nothing announces a change to a stand-in for /sys: look now and then.
void FileView::poll()
{
    QTimer::singleShot(350, this, [this, p = m_native] {
        if (!m_watch || p != m_native)
            return;
        QByteArray now;
        paths::readVirtual(m_native, &now);
        if (now != m_data && m_loaded) {
            m_data = now;
            emit fileChanged();
        }
        poll();
    });
}
void FileView::onFs()
{
    if (!m_watcher)
        return;
    const auto s = stamp(m_native);
    if (QFileInfo::exists(m_native) && !m_watcher->files().contains(m_native))
        m_watcher->addPath(m_native);
    if (s.first == m_stampTime && s.second == m_stampSize)
        return;
    std::tie(m_stampTime, m_stampSize) = s;
    emit fileChanged();
}
void FileView::reload()
{
    if (m_native.isEmpty())
        return;
    m_pending = true;
    if (m_blockAll || (m_blockLoading && !m_loaded))
        load();
    else
        m_loadTimer.start();
}
void FileView::load()
{
    m_pending = false;
    m_loadTimer.stop();
    QByteArray d;
    int err = 0;
    if (paths::isVirtual(m_native)) {
        if (!paths::readVirtual(m_native, &d))
            err = FileViewError::FileNotFound;
    } else {
        const QFileInfo i(m_native);
        QFile f(m_native);
        if (!i.exists())
            err = FileViewError::FileNotFound;
        else if (i.isDir())
            err = FileViewError::NotAFile;
        else if (!f.open(QIODevice::ReadOnly))
            err = FileViewError::PermissionDenied;
        else
            d = f.readAll();
        std::tie(m_stampTime, m_stampSize) = stamp(m_native);
    }
    if (err) {
        if (m_print)
            qmlWarning(this) << "couldn't read " << m_native << ": " << FileViewError::toString(err);
        m_loaded = false;
        m_data.clear();
        emit loadedChanged();
        emit loadFailed(err);
        return;
    }
    const bool diff = d != m_data;
    m_data = d;
    m_loaded = true;
    if (m_adapter) {
        QJsonParseError pe;
        const QJsonDocument doc = QJsonDocument::fromJson(d, &pe);
        if (doc.isObject())
            m_adapter->load(doc.object());
        else if (m_print)
            qmlWarning(this) << m_native << ": " << pe.errorString();
    }
    emit loadedChanged();
    if (diff) {
        ++m_revision;
        emit textChanged();
        emit dataChanged();
    }
    emit loaded();
}
QString FileView::readText() { return QString::fromUtf8(readData()); }
QByteArray FileView::readData()
{
    if (m_native.isEmpty())
        m_native = paths::toNative(m_path);
    if (!m_native.isEmpty() && ((!m_loaded && (m_blockLoading || m_blockAll)) || (m_pending && m_blockAll)))
        load();
    return m_data;
}
void FileView::write(const QByteArray &d)
{
    if (m_native.isEmpty())
        return;
    if (paths::isVirtual(m_native))
        return;
    QDir().mkpath(QFileInfo(m_native).path());
    bool ok = false;
    if (m_atomic) {
        QSaveFile f(m_native);
        ok = f.open(QIODevice::WriteOnly) && f.write(d) == d.size() && f.commit();
    }
    if (!ok) {
        QFile f(m_native);
        ok = f.open(QIODevice::WriteOnly | QIODevice::Truncate) && f.write(d) == d.size();
    }
    if (!ok) {
        if (m_print)
            qmlWarning(this) << "couldn't write " << m_native;
        emit saveFailed(FileViewError::PermissionDenied);
        return;
    }
    m_data = d;
    m_loaded = true;
    std::tie(m_stampTime, m_stampSize) = stamp(m_native);
    if (m_watcher && !m_watcher->files().contains(m_native))
        m_watcher->addPath(m_native);
    emit loadedChanged();
    ++m_revision;
        emit textChanged();
    emit dataChanged();
    emit saved();
}
void FileView::writeAdapter()
{
    if (m_adapter)
        write(QJsonDocument(m_adapter->save()).toJson(QJsonDocument::Indented));
}

// ── Socket ──────────────────────────────────────────────────────────────────
Socket::Socket(QObject *p) : QObject(p)
{
    connect(&m_socket, &QLocalSocket::connected, this, &Socket::connectionStateChanged);
    connect(&m_socket, &QLocalSocket::disconnected, this, [this] { m_want = false; if (m_parser) m_parser->finish(); emit connectionStateChanged(); });
    connect(&m_socket, &QLocalSocket::errorOccurred, this, [this](QLocalSocket::LocalSocketError e) { m_want = false; emit error(int(e)); });
    connect(&m_socket, &QLocalSocket::readyRead, this, [this] { const QByteArray d = m_socket.readAll(); if (m_parser) m_parser->feed(d); });
}
void Socket::setConnected(bool c)
{
    m_want = c;
    if (!c) {
        m_socket.disconnectFromServer();
    } else if (!m_path.isEmpty() && m_socket.state() == QLocalSocket::UnconnectedState) {
#ifdef Q_OS_WIN
        m_socket.connectToServer(paths::pipeName(QFileInfo(m_path).fileName()));
#else
        m_socket.connectToServer(m_path);
#endif
    }
}

// ── IpcHandler ──────────────────────────────────────────────────────────────
QList<IpcHandler *> IpcHandler::s_all;
IpcHandler::~IpcHandler() { s_all.removeAll(this); }
void IpcHandler::componentComplete() { s_all.removeAll(this); s_all << this; }

static QString ipcType(const QMetaType &t)
{
    switch (t.id()) {
    case QMetaType::Void: case QMetaType::QVariant: return "void"; // (or no type given)
    case QMetaType::QString: return "string";
    case QMetaType::Int: return "int";
    case QMetaType::Bool: return "bool";
    case QMetaType::Double: return "real";
    case QMetaType::QColor: return "color";
    default: return {};
    }
}
static QList<QMetaMethod> ipcMethods(const QObject *o)
{
    QList<QMetaMethod> l;
    const QMetaObject *mo = o->metaObject();
    for (int i = IpcHandler::staticMetaObject.methodCount(); i < mo->methodCount(); ++i) {
        const QMetaMethod m = mo->method(i);
        if (m.methodType() == QMetaMethod::Signal || m.name().startsWith("_"))
            continue;
        bool ok = !ipcType(m.returnMetaType()).isEmpty();
        for (int a = 0; a < m.parameterCount(); ++a)
            ok = ok && !ipcType(m.parameterMetaType(a)).isEmpty();
        if (ok)
            l << m;
    }
    return l;
}
QString IpcHandler::describe() const
{
    QString s = "target " + m_target + "\n";
    for (const QMetaMethod &m : ipcMethods(this)) {
        QStringList args;
        for (int a = 0; a < m.parameterCount(); ++a)
            args << QString::fromUtf8(m.parameterNames().value(a)) + ": " + ipcType(m.parameterMetaType(a));
        s += "  function " + QString::fromUtf8(m.name()) + "(" + args.join(", ") + "): " + ipcType(m.returnMetaType()) + "\n";
    }
    return s;
}
QString IpcHandler::show()
{
    QString s;
    for (const IpcHandler *h : s_all)
        if (h->m_enabled && !h->m_target.isEmpty())
            s += h->describe();
    return s;
}
bool IpcHandler::call(const QString &fn, const QStringList &args, QString *out)
{
    for (const QMetaMethod &m : ipcMethods(this)) {
        if (QString::fromUtf8(m.name()) != fn)
            continue;
        if (m.parameterCount() != args.size()) {
            *out = QStringLiteral("Too %1 arguments provided (%2 required but %3 were provided.)").arg(args.size() < m.parameterCount() ? "few" : "many").arg(m.parameterCount()).arg(args.size());
            return false;
        }
        QVariant values[8];
        QVariant ret;
        const int kind = m.returnMetaType().id();
        if (kind != QMetaType::Void && kind != QMetaType::QVariant)
            ret = QVariant(m.returnMetaType());
        QVariant any;
        void *argv[9] = {kind == QMetaType::QVariant ? static_cast<void *>(&any) : ret.isValid() ? ret.data() : nullptr};
        for (int i = 0; i < args.size() && i < 8; ++i) {
            values[i] = args[i];
            const QMetaType t = m.parameterMetaType(i);
            if (t.id() == QMetaType::QVariant) { argv[i + 1] = &values[i]; continue; }
            if (t.id() == QMetaType::Bool) {
                if (args[i] != "true" && args[i] != "false" && args[i] != "0" && args[i] != "1") { *out = "Unable to parse argument as bool"; return false; }
                values[i] = args[i] == "true" || args[i] == "1";
            } else if (!values[i].convert(t)) {
                *out = "Unable to parse argument " + QString::number(i + 1) + " as " + ipcType(t);
                return false;
            }
            argv[i + 1] = values[i].data();
        }
        QMetaObject::metacall(this, QMetaObject::InvokeMetaMethod, m.methodIndex(), argv);
        *out = ret.isValid() ? (ret.typeId() == QMetaType::Bool ? (ret.toBool() ? "true" : "false") : ret.toString()) : QString();
        return true;
    }
    *out = "Function not found.";
    return false;
}
bool IpcHandler::dispatch(const QStringList &args, QString *out)
{
    if (args.size() < 2) {
        *out = "usage: qs ipc call TARGET FUNCTION [ARGS…]";
        return false;
    }
    for (IpcHandler *h : std::as_const(s_all))
        if (h->m_enabled && h->m_target == args[0])
            return h->call(args[1], args.mid(2), out);
    *out = "Target not found.";
    return false;
}

// ── QtCore's Settings and StandardPaths ─────────────────────────────────────
// Qt's own put things into AppData on Windows; the shell keeps them in
// ~/.config, as on Linux. The module in qrc:/astral/qml/QtCore takes its place.
class PathsQml : public QObject {
    Q_OBJECT
public:
    enum StandardLocation { ConfigLocation = QStandardPaths::ConfigLocation, GenericConfigLocation = QStandardPaths::GenericConfigLocation, CacheLocation = QStandardPaths::CacheLocation,
        GenericCacheLocation = QStandardPaths::GenericCacheLocation, HomeLocation = QStandardPaths::HomeLocation, PicturesLocation = QStandardPaths::PicturesLocation, GenericDataLocation = QStandardPaths::GenericDataLocation };
    Q_ENUM(StandardLocation)
    Q_INVOKABLE QUrl writableLocation(StandardLocation l) const
    {
        const char *sub = l == ConfigLocation || l == GenericConfigLocation ? "/.config" : l == CacheLocation || l == GenericCacheLocation ? "/.cache" : l == PicturesLocation ? "/Pictures" : l == GenericDataLocation ? "/.local/share" : "";
        return QUrl::fromLocalFile(paths::home() + sub);
    }
    Q_INVOKABLE QList<QUrl> standardLocations(StandardLocation l) const { return {writableLocation(l)}; }
};
class SettingsQml : public QObject, public QQmlParserStatus {
    Q_OBJECT
    Q_INTERFACES(QQmlParserStatus)
    Q_PROPERTY(QUrl location MEMBER m_location NOTIFY placeChanged)
    Q_PROPERTY(QString category MEMBER m_category NOTIFY placeChanged)
    Q_PROPERTY(QQmlListProperty<QObject> children_ READ kids DESIGNABLE false)
    Q_CLASSINFO("DefaultProperty", "children_")
signals:
    void placeChanged();
public:
    ~SettingsQml() override { save(); }
    void classBegin() override {}
    void componentComplete() override
    {
        if (m_location.isEmpty()) m_location = QUrl::fromLocalFile(paths::home() + "/.config/quickshell/astral.conf");
        QSettings s(m_location.toLocalFile(), QSettings::IniFormat);
        s.beginGroup(m_category);
        m_timer.setSingleShot(true);
        m_timer.setInterval(300);
        connect(&m_timer, &QTimer::timeout, this, &SettingsQml::save);
        const QMetaMethod slot = metaObject()->method(metaObject()->indexOfSlot("touched()"));
        for (int i = staticMetaObject.propertyCount(); i < metaObject()->propertyCount(); ++i) {
            const QMetaProperty p = metaObject()->property(i);
            const QVariant now = p.read(this), kept = s.value(p.name());
            if (kept.isValid()) {
                QVariant v = kept;
                if (now.isValid() && now.metaType() != QMetaType::fromType<QJSValue>()) v.convert(now.metaType());
                p.write(this, v);
            }
            if (p.hasNotifySignal()) connect(this, p.notifySignal(), this, slot);
        }
        m_ready = true;
    }
    Q_INVOKABLE void sync() { save(); }
    Q_INVOKABLE QVariant value(const QString &key, const QVariant &fallback = {}) const { QSettings s(m_location.toLocalFile(), QSettings::IniFormat); s.beginGroup(m_category); return s.value(key, fallback); }
    Q_INVOKABLE void setValue(const QString &key, const QVariant &v) { QSettings s(m_location.toLocalFile(), QSettings::IniFormat); s.beginGroup(m_category); s.setValue(key, v); }
public slots:
    void touched() { if (m_ready) { m_dirty = true; m_timer.start(); } }
private:
    void save()
    {
        if (!m_dirty) return;
        m_dirty = false;
        QSettings s(m_location.toLocalFile(), QSettings::IniFormat);
        s.beginGroup(m_category);
        for (int i = staticMetaObject.propertyCount(); i < metaObject()->propertyCount(); ++i) {
            QVariant v = metaObject()->property(i).read(this);
            if (v.metaType() == QMetaType::fromType<QJSValue>()) v = v.value<QJSValue>().toVariant();
            s.setValue(metaObject()->property(i).name(), v);
        }
    }
    QQmlListProperty<QObject> kids() { return {this, &m_kids}; }
    QList<QObject *> m_kids; QUrl m_location; QString m_category; QTimer m_timer; bool m_ready = false, m_dirty = false;
};

void registerIo()
{
    qmlRegisterType<SettingsQml>("QtCore", 6, 0, "Settings");
    qmlRegisterSingletonType<PathsQml>("QtCore", 6, 0, "StandardPaths", [](QQmlEngine *, QJSEngine *) -> QObject * { return new PathsQml; });
    const char *u = "Quickshell.Io";
    qmlRegisterType<Process>(u, 1, 0, "Process");
    qmlRegisterType<SplitParser>(u, 1, 0, "SplitParser");
    qmlRegisterType<StdioCollector>(u, 1, 0, "StdioCollector");
    qmlRegisterUncreatableType<DataStreamParser>(u, 1, 0, "DataStreamParser", "");
    qmlRegisterType<FileView>("Astral.Private", 1, 0, "FileViewBase");
    qmlRegisterType(QUrl("qrc:/astral/qml/io/FileView.qml"), u, 1, 0, "FileView");
    qmlRegisterType<JsonAdapter>(u, 1, 0, "JsonAdapter");
    qmlRegisterType<JsonObject>(u, 1, 0, "JsonObject");
    qmlRegisterType<Socket>(u, 1, 0, "Socket");
    qmlRegisterType<IpcHandler>(u, 1, 0, "IpcHandler");
    qmlRegisterSingletonType<FileViewError>(u, 1, 0, "FileViewError", [](QQmlEngine *, QJSEngine *) -> QObject * { return new FileViewError; });
}
#include "io.moc"
