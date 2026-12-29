// astral.exe: the desktop.
//
//   astral                       the shell (~/.config/quickshell/shell.qml)
//   astral -p <file>             another root, e.g. Lock.qml
//   astral --control             Astral Control: on, off, and themes
//   astral --splash <kind>       the boot or shutdown animation on its own
//   astral --watchdog <pid>      (Windows) locks the PC if the lock screen dies
//   astral --restore-windows     (Windows) undoes what a killed shell left changed
#include "control.h"
#include "core.h"
#include "icons.h"
#include "io.h"
#include "paths.h"
#include "platform.h"
#include "services.h"
#include "splash.h"
#include "files.h"
#include "window.h"
#include "wm.h"
#include <QBuffer>
#include <QClipboard>
#include <QMimeData>
#include <QPainter>
#include <QScreen>
#include <QDateTime>
#include <QMutex>
#include <QDir>
#include <QDirIterator>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QPalette>
#include <memory>
#include <QPixmapCache>
#include <private/qquickpixmap_p.h>
#include <QTimer>
#include <QQmlApplicationEngine>
#include <QQmlAbstractUrlInterceptor>
#include <QQuickStyle>
#include <QRegularExpression>
#include <QQuickWindow>
#include <QStyleHints>
#include <QThreadPool>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

static QFile s_log;

static void logTo(QtMsgType type, const QMessageLogContext &, const QString &msg)
{
    static const char *names[] = {"DEBUG", "WARN", "ERROR", "FATAL", "INFO"};
    const QByteArray line = QDateTime::currentDateTime().toString("HH:mm:ss.zzz ").toUtf8() + names[type] + ' ' + msg.toUtf8() + '\n';
    static QMutex lock;
    QMutexLocker l(&lock);
    if (s_log.isOpen()) {
        s_log.write(line);
        s_log.flush();
    }
#ifdef Q_OS_WIN
    FILE *err = __acrt_iob_func(2);
#else
    FILE *err = ::stderr;
#endif
    fputs(line.constData(), err);
    fflush(err);
}

static QJsonObject settings()
{
    QFile f(paths::home() + "/.config/astral/astral.json");
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(f.readAll()).object();
}

// `import qs.services`: every folder of the shell is a module. Quickshell
// makes that up as it goes; Qt wants a qmldir in each.
static void writeModules(const QString &root)
{
    QDirIterator it(root, QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    QStringList dirs{root};
    while (it.hasNext())
        dirs << it.next();
    for (const QString &d : std::as_const(dirs)) {
        const QStringList files = QDir(d).entryList({"*.qml"}, QDir::Files, QDir::Name);
        const QString rel = QDir(root).relativeFilePath(d);
        if (files.isEmpty() || rel.startsWith(".git"))
            continue;
        QByteArray out = "module qs" + (rel == "." ? QByteArray() : "." + QString(rel).replace('/', '.').toUtf8()) + "\n";
        for (const QString &f : files) {
            const QString type = f.chopped(4);
            if (!type[0].isUpper())
                continue;
            QFile q(d + "/" + f);
            bool single = false;
            if (q.open(QIODevice::ReadOnly)) {
                const QByteArray head = q.read(4096);
                const int at = head.indexOf("pragma Singleton");
                single = at == 0 || (at > 0 && head[at - 1] == '\n');
            }
            out += (single ? "singleton " : "") + type.toUtf8() + " 1.0 " + f.toUtf8() + "\n";
        }
        QFile q(d + "/qmldir");
        if (q.open(QIODevice::ReadOnly) && q.readAll() == out)
            continue;
        q.close();
        if (q.open(QIODevice::WriteOnly | QIODevice::Truncate))
            q.write(out);
    }
}

// The folder above the shell under the name `qs`, for the import path.
static QString importRoot(const QString &shellDir)
{
    const QString root = paths::home() + "/.config/.astral";
    const QString link = root + "/qs";
    QDir().mkpath(root);
    if (QFileInfo(link).exists() && QFileInfo(link + "/shell.qml").exists()
        && QDir(link).canonicalPath() == QDir(shellDir).canonicalPath())
        return root;
#ifdef Q_OS_WIN
    QDir().rmdir(link);
    QProcess p;
    p.setProgram("cmd.exe");
    p.setNativeArguments("/d /c mklink /J \"" + QDir::toNativeSeparators(link) + "\" \"" + QDir::toNativeSeparators(shellDir) + "\"");
    hideConsole(p);
    p.start();
    p.waitForFinished(5000);
#else
    QFile::remove(link);
    QFile::link(shellDir, link);
#endif
    return root;
}

// ── Requests from the command line tools ────────────────────────────────────
static QByteArray answer(const QJsonObject &q)
{
    const QString what = q["do"].toString();
    QStringList args;
    for (const auto &v : q["args"].toArray())
        args << v.toString();
    QString out;
    bool ok = true;
    if (what == "hyprctl") {
        out = Wm::get()->request(args, &ok);
    } else if (what == "ipc") {
        if (args.value(0) == "show")
            out = IpcHandler::show();
        else
            ok = IpcHandler::dispatch(args.value(0) == "call" ? args.mid(1) : args, &out);
    } else if (what == "notify") {
        auto *s = NotificationServer::active();
        Notification *n = s ? s->post(q["data"].toObject().toVariantMap()) : nullptr;
        ok = s != nullptr;
        out = n ? QString::number(n->id) : "0";
    } else if (what == "radio") {
        if (args.value(1) == "on" || args.value(1) == "off")
            platform::setRadio(args[0], args[1] == "on");
        bool present = false;
        const bool on = platform::radioOn(args.value(0), &present);
        out = QString::fromUtf8(QJsonDocument(QJsonObject{{"on", on}, {"present", present}}).toJson(QJsonDocument::Compact));
    } else if (what == "media") {
        QString app = args.value(2);
        QJsonArray all;
        for (const auto &m : platform::mediaSessions()) {
            if (app.isEmpty() || (args.value(0) != "list" && m.state == 1 && args.value(2).isEmpty()))
                app = m.app;
            all << QJsonObject{{"app", m.app}, {"name", m.name}, {"title", m.title}, {"artist", m.artist}, {"album", m.album}, {"art", m.art},
                               {"state", m.state}, {"position", m.position}, {"length", m.length}};
        }
        if (args.value(0) == "list")
            out = QString::fromUtf8(QJsonDocument(all).toJson(QJsonDocument::Compact));
        else if (!app.isEmpty())
            platform::mediaCommand(app, args.value(0), args.value(1).toDouble());
        else
            ok = false;
    } else if (what == "audio") { // volume 5%+ | 5%- | 0.4 | 40%; mute toggle|0|1
        for (const auto &n : platform::audioNodes()) {
            if (!n.sink || !n.isDefault) continue;
            const QString v = args.value(1);
            if (args.value(0) == "mute") { platform::setNodeMuted(n.id, v == "toggle" ? !n.muted : v == "1"); continue; }
            const bool pc = v.contains('%');
            const double x = QString(v).remove(QRegularExpression("[%+-]")).toDouble() / (pc ? 100 : 1);
            platform::setNodeVolume(n.id, v.contains('+') ? n.volume + x : v.contains('-') ? n.volume - x : x);
        }
    } else if (what == "brightness") {
        QByteArray now;
        platform::virtualFile("/sys/class/backlight/win/brightness", &now);
        const QString v = args.value(0);
        const int x = QString(v).remove(QRegularExpression("[%+-]")).toInt();
        if (!v.isEmpty()) platform::setBrightness(v.contains('+') ? now.trimmed().toInt() + x : v.contains('-') ? now.trimmed().toInt() - x : x);
        out = QString::fromLatin1(now.trimmed());
    } else if (what == "snapshot") { // for bug reports: our windows as we draw them, whatever Windows makes of it
        QList<QWindow *> order = platform::stacking(QGuiApplication::allWindows());
        QImage all(QGuiApplication::primaryScreen()->geometry().size(), QImage::Format_ARGB32_Premultiplied);
        all.fill(QColor(args.value(1, "#000000")));
        QPainter p(&all);
        for (QWindow *w : order)
            if (auto *q = qobject_cast<QQuickWindow *>(w); q && q->isVisible() && q->width() > 1 && q->height() > 1) {
                QImage i = q->grabWindow();
                i.setDevicePixelRatio(1);
                p.setOpacity(q->opacity());
                p.drawImage(QRect(q->position(), q->size()), i);
            }
        p.end();
        ok = all.save(paths::toNative(args.value(0)));
    } else if (what == "launch-name") {
        ok = false;
        for (const auto &a : platform::installedApps())
            if (!ok && a.name.startsWith(args.value(0), Qt::CaseInsensitive)) { platform::launchApp(a.id); ok = true; }
    } else if (what == "launch") {
        platform::launchApp(args.value(0));
    } else if (what == "leave") { // shutdown reboot logoff suspend
        splash::leave(args.value(0));
    } else if (what == "status") { // answered at all: it's up
    } else if (what == "quit") {
        QMetaObject::invokeMethod(qApp, &QCoreApplication::quit, Qt::QueuedConnection);
    } else {
        ok = false;
        out = "unknown request " + what;
    }
    return QJsonDocument(QJsonObject{{"ok", ok}, {"out", out}}).toJson(QJsonDocument::Compact) + "\n";
}

static QLocalServer *serve(const QString &name, QObject *parent, QByteArray (*reply)(const QJsonObject &) = answer)
{
    auto *server = new QLocalServer(parent);
    server->setSocketOptions(QLocalServer::UserAccessOption);
    QLocalServer::removeServer(name);
    if (!server->listen(name)) {
        qWarning() << "no request server:" << server->errorString();
        return server;
    }
    QObject::connect(server, &QLocalServer::newConnection, server, [server, reply] {
        while (QLocalSocket *s = server->nextPendingConnection()) {
            QObject::connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater);
            auto handle = [s, reply] {
                while (s->canReadLine()) {
                    const QByteArray line = s->readLine();
                    s->write(reply(QJsonDocument::fromJson(line).object()));
                    s->flush();
                    s->disconnectFromServer();
                }
            };
            QObject::connect(s, &QLocalSocket::readyRead, s, handle);
            handle();
        }
    });
    return server;
}

// cliphist's part: what is copied goes into ~/.cache/astral/clip.
static void keepClipboard(QObject *parent)
{
    auto *settle = new QTimer(parent);
    settle->setSingleShot(true);
    settle->setInterval(120);
    QObject::connect(QGuiApplication::clipboard(), &QClipboard::dataChanged, settle, qOverload<>(&QTimer::start));
    QObject::connect(settle, &QTimer::timeout, settle, [] {
        if (platform::clipboardPrivate()) return; // a password manager asked not to be kept
        const QMimeData *m = QGuiApplication::clipboard()->mimeData();
        if (!m) return;
        QByteArray data, preview;
        QString ext = ".txt";
        if (m->hasText()) {
            data = m->text().toUtf8();
            if (data.trimmed().isEmpty()) return;
            preview = m->text().left(300).simplified().left(100).toUtf8();
        } else if (m->hasImage()) {
            const QImage i = qvariant_cast<QImage>(m->imageData());
            if (i.isNull()) return;
            QBuffer b(&data);
            b.open(QIODevice::WriteOnly);
            i.save(&b, "PNG");
            ext = ".png";
            const double kib = data.size() / 1024.0;
            preview = QString("[[ binary data %1 %2 png %3x%4 ]]").arg(kib < 1024 ? kib : kib / 1024, 0, 'f', 0).arg(kib < 1024 ? "KiB" : "MiB").arg(i.width()).arg(i.height()).toUtf8();
        } else return;
        const QString dir = paths::cacheDir() + "/astral/clip/";
        QDir().mkpath(dir);
        QFile index(dir + "index");
        QList<QByteArray> lines;
        if (index.open(QIODevice::ReadOnly)) lines = index.readAll().split('\n');
        index.close();
        lines.removeAll(QByteArray());
        qint64 id = 1;
        for (qsizetype i = lines.size() - 1; i >= 0; --i) {
            const QByteArray old = lines[i].left(lines[i].indexOf('\t'));
            id = qMax(id, old.toLongLong() + 1);
            if (lines[i].mid(old.size() + 1) != preview) continue; // the same again moves to the top
            QFile f(dir + old + ext);
            if (f.open(QIODevice::ReadOnly) && f.readAll() == data) { f.close(); f.remove(); lines.removeAt(i); }
        }
        QFile f(dir + QString::number(id) + ext);
        if (!f.open(QIODevice::WriteOnly)) return;
        f.write(data);
        lines << QByteArray::number(id) + '\t' + preview;
        while (lines.size() > 750) { const QString old = lines.takeFirst().split('\t').value(0); QFile::remove(dir + old + ".txt"); QFile::remove(dir + old + ".png"); }
        if (index.open(QIODevice::WriteOnly | QIODevice::Truncate)) index.write(lines.join('\n') + '\n');
    });
}

// Theme and colours programs' own dialogs would use; the shell brings its own.
static void look(QGuiApplication &app)
{
    QPalette p;
    p.setColor(QPalette::Window, QColor("#170706"));
    p.setColor(QPalette::WindowText, QColor("#f6e7e4"));
    p.setColor(QPalette::Base, QColor("#0e0707"));
    p.setColor(QPalette::Text, QColor("#f6e7e4"));
    p.setColor(QPalette::Button, QColor("#170706"));
    p.setColor(QPalette::ButtonText, QColor("#f6e7e4"));
    p.setColor(QPalette::Highlight, QColor("#ff5449"));
    app.setPalette(p);
}

static void loadFonts()
{
    // Installed per user as well; loading them here too means the shell looks
    // right before the first sign-out.
    QDirIterator it(paths::dataDir() + "/fonts", {"*.ttf", "*.otf", "*.ttc"}, QDir::Files, QDirIterator::Subdirectories);
    // FreeType knows the Nerd Fonts by their short names only: "JetBrainsMono NF".
    const auto known = [](const QString &family) {
        const QString shorter = QString(family).replace(" Nerd Font", " NF");
        return QFontDatabase::hasFamily(shorter) ? shorter : family;
    };
    QSet<QString> families;
    while (it.hasNext())
        for (const QString &family : QFontDatabase::applicationFontFamilies(QFontDatabase::addApplicationFont(it.next()))) families << family;
    for (const QString &family : std::as_const(families))
        if (family.endsWith(" NF")) QFont::insertSubstitution(QString(family).replace(" NF", " Nerd Font"), family);
    // What fontconfig answers for the families that aren't there, "monospace" first.
    QFile aliases(paths::dataDir() + "/fonts/aliases.json");
    if (aliases.open(QIODevice::ReadOnly)) {
        const QJsonObject o = QJsonDocument::fromJson(aliases.readAll()).object();
        for (auto i = o.begin(); i != o.end(); ++i)
            QFont::insertSubstitution(i.key(), known(i.value().toString()));
    }
    // The Linux desktop's defaults (gsettings: Adwaita Sans 10.5pt at 96 dpi).
    QFont f("Adwaita Sans");
    f.setPixelSize(14);
    f.setHintingPreference(QFont::PreferNoHinting);
    QGuiApplication::setFont(f);
    QFontDatabase::addApplicationFallbackFontFamily(QChar::Script_Common, known("JetBrainsMono Nerd Font"));
}

// What starting up and closed panels leave behind goes back to Windows, once
// things have been quiet for a moment.
static void keepSmall(QQmlEngine &engine, QObject *parent)
{
    auto *quiet = new QTimer(parent);
    quiet->setSingleShot(true);
    QObject::connect(quiet, &QTimer::timeout, &engine, [&engine, quiet, again = std::make_shared<bool>(true)] {
        // Twice: a panel's code can go only once the panel has.
        if (*again) quiet->start(8000);
        *again = !*again;
        engine.collectGarbage();
        engine.trimComponentCache();
        QPixmapCache::clear();
        ProxyWindow::releaseHidden();
        QQuickPixmap::purgeCache();
        platform::trimGraphics();
#ifdef Q_OS_WIN
        HANDLE heaps[256];
        const DWORD n = GetProcessHeaps(256, heaps);
        for (DWORD i = 0; i < qMin<DWORD>(n, 256); ++i) HeapCompact(heaps[i], 0);
#endif
    });
    quiet->start(8000);
    ProxyWindow::onLetGo = [quiet] { quiet->start(4000); };
}

int main(int argc, char **argv)
{
    // Read before Qt starts, so by hand.
    QString root, splashKind;
    bool lockRole = false;
    for (int i = 1; i < argc; ++i) {
        const QByteArray a = argv[i];
        if ((a == "-p" || a == "--path") && i + 1 < argc)
            root = QString::fromLocal8Bit(argv[++i]);
        else if (a == "--splash" && i + 1 < argc)
            splashKind = QString::fromLocal8Bit(argv[++i]);
#ifdef Q_OS_WIN
        else if (a == "--watchdog" && i + 1 < argc)
            return platform::watchdog(QByteArray(argv[++i]).toUInt());
        else if (a == "--restore-windows")
            return platform::restoreEverything();
#endif
    }
    QStringList folders;
    const auto called = [&](const char *name, const char *option) { return QFileInfo(QString::fromLocal8Bit(argv[0])).completeBaseName().compare(QLatin1String(name), Qt::CaseInsensitive) == 0 || (argc > 1 && !strcmp(argv[1], option)); };
    const bool manager = called("files", "--files"), controls = called("astral-control", "--control");
    if (!root.isEmpty())
        root = paths::toNative(root);
    lockRole = QFileInfo(root).fileName() == "Lock.qml";

    const QJsonObject cfg = settings();
    // The shell is drawn for a 1600×1000 desktop at 1.6; keep that size here
    // whatever Windows' own scale is.
    if (!qEnvironmentVariableIsSet("ASTRAL_NO_SCALE")) {
        double scale = cfg["scale"].toDouble(0);
        const double factor = platform::earlyScale(scale);
        qputenv("QT_ENABLE_HIGHDPI_SCALING", "0");
        qputenv("QT_SCALE_FACTOR", QByteArray::number(factor));
    }
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
    const QString api = cfg["renderer"].toString();
    if (api == "opengl") QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);
    else if (api == "software") QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
    else if (api == "vulkan") QQuickWindow::setGraphicsApi(QSGRendererInterface::Vulkan);
    // By default every window draws on a thread and a graphics device of its
    // own, and the shell has dozens. One of each does for all of them.
    const bool oneDevice = root.isEmpty() && splashKind.isEmpty() && !manager && !controls && (api.isEmpty() || api == "d3d11") && !qEnvironmentVariableIsSet("QSG_RENDER_LOOP");
    if (oneDevice) qputenv("QSG_RENDER_LOOP", "basic");
    // Small pictures share a texture in each window, by default as large as the
    // window. This is plenty for icons.
    if (!qEnvironmentVariableIsSet("QSG_ATLAS_WIDTH")) { qputenv("QSG_ATLAS_WIDTH", "512"); qputenv("QSG_ATLAS_HEIGHT", "512"); }
    qputenv("QML_XHR_ALLOW_FILE_READ", "1");
    qputenv("QML_XHR_ALLOW_FILE_WRITE", "1");
    QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);
#ifdef Q_OS_WIN
    // The desktop's fonts come to 138 MB. DirectWrite keeps a copy of a font for
    // every weight and size it's used in; FreeType reads each once.
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM", "windows:fontengine=freetype");
#endif

    QGuiApplication app(argc, argv);
    app.setApplicationName(lockRole ? "astral-lock" : "astral");
    app.setOrganizationName("quickshell");
    app.setQuitOnLastWindowClosed(false);
    QThreadPool::globalInstance()->setMaxThreadCount(qMax(8, QThread::idealThreadCount()));
    QDir().mkpath(paths::cacheDir() + "/astral");
    if (controls) { // before the log is opened: it belongs to the one that runs
        const QString name = paths::pipeName("control");
        if (!platform::onlyOne(name, 100)) { // the one there is comes to the front
#ifdef Q_OS_WIN
            AllowSetForegroundWindow(ASFW_ANY);
#endif
            QLocalSocket s;
            s.connectToServer(name);
            if (s.waitForConnected(2000)) { s.write("{}\n"); s.waitForReadyRead(3000); }
            return 0;
        }
    }
    s_log.setFileName(paths::cacheDir() + "/astral/" + (lockRole ? "lock.log" : manager ? "files.log" : controls ? "control.log" : splashKind.isEmpty() ? root.isEmpty() ? "shell.log" : "extra.log" : "splash.log"));
    if (!s_log.open(QIODevice::WriteOnly | QIODevice::Truncate)) {}
    qInstallMessageHandler(logTo);

    QQuickStyle::setStyle("Basic");
    loadFonts();
    look(app);
    app.styleHints()->setColorScheme(Qt::ColorScheme::Dark);

    if (!splashKind.isEmpty())
        return splash::run(app, splashKind);
    if (manager) {
        for (const QString &a : app.arguments().mid(1)) if (!a.startsWith("--")) folders << a;
        return files::run(app, folders);
    }
    if (controls) {
        serve(paths::pipeName("control"), &app, [](const QJsonObject &) { return control::show(); });
        return control::run(app);
    }

    const QString file = root.isEmpty() ? paths::configDir() + "/shell.qml"
        : QFileInfo(root).isDir() ? root + "/shell.qml" : root;
    const bool shell = root.isEmpty();
    if (!QFileInfo(file).exists()) {
        qCritical() << "no shell at" << file;
        return 2;
    }

    if ((shell || lockRole) && !platform::onlyOne(paths::pipeName(lockRole ? "lock" : "shell"), shell ? 4000 : 100)) {
        qWarning() << "already running";
        return 0;
    }

    g_shellDir = QFileInfo(file).absolutePath();
    writeModules(g_shellDir);
    const QString importPath = importRoot(g_shellDir);

    registerCore();
    registerIo();
    registerWindows();
    registerWm();
    registerServices();

    splash::Boot boot;
    if (shell) {
        if (oneDevice) platform::shareGraphics();
        platform::startup();
        if (cfg["bootAnimation"].toBool(true) && platform::freshLogin())
            boot.show();
    }

    QQmlApplicationEngine engine;
    if (qEnvironmentVariableIsSet("ASTRAL_QML_DIR")) // testing beside a real Quickshell
        engine.setImportPathList({qEnvironmentVariable("ASTRAL_QML_DIR")});
    // "file://" + "C:/x", as "C:/x" comes out of a command: C is no host.
    struct Drives : QQmlAbstractUrlInterceptor {
        QUrl intercept(const QUrl &u, DataType) override
        {
            if (u.host().size() != 1 || !u.isLocalFile()) return u;
            QUrl fixed = u;
            fixed.setPath("/" + u.host().toUpper() + ":" + u.path());
            fixed.setHost(QString());
            return fixed;
        }
    };
    static Drives drives;
    engine.addUrlInterceptor(&drives);
    engine.addImportPath(importPath);
    engine.addImportPath("qrc:/astral/qml");
    engine.addImageProvider("icon", new IconProvider);
    engine.addImageProvider("tray", new TrayImageProvider);
    engine.setOutputWarningsToStandardError(true);
    QObject::connect(&engine, &QQmlEngine::quit, &app, &QCoreApplication::quit);
    QObject::connect(&engine, &QQmlEngine::exit, &app, [](int c) { QCoreApplication::exit(c); });

    if (shell) {
        serve(paths::pipeName("shell"), &app);
        Wm::get()->start();
        keepClipboard(&app);
    } else {
        serve(paths::pipeName(lockRole ? "lock" : "extra"), &app);
    }

    bool failed = false;
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app, [&] { failed = true; });
    engine.load(QUrl::fromLocalFile(importPath + "/qs/" + QFileInfo(file).fileName()));
    if (failed || engine.rootObjects().isEmpty()) {
        qCritical() << "the shell didn't load";
        if (shell) {
            Wm::get()->stop();
            platform::shutdownCleanup();
        }
        return 3;
    }
    if (shell)
        boot.finish();

    if (shell) keepSmall(engine, &app);

    const int code = app.exec();
    ProxyWindow::onLetGo = nullptr;
    if (shell) {
        Wm::get()->stop();
        platform::shutdownCleanup();
    }
    return code;
}
