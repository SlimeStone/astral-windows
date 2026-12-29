// Astral Control. It is a program of its own beside the shell: it starts it,
// asks it to stop, and hands it a theme by writing the settings the shell
// watches anyway. A theme is data only; nothing in one is ever run.
#include "control.h"
#include "io.h"
#include "paths.h"
#include "platform.h"
#include <QCoreApplication>
#include <QDebug>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QPointer>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QWindow>
#ifdef Q_OS_WIN
#include "win.h"
#include <dwmapi.h>
#include <shobjidl.h>
#endif

using namespace Qt::StringLiterals;

static constexpr int FORMAT = 1;
static QString bundledDir() { return paths::appDir() + "/themes"; }
static QString userDir() { return paths::home() + "/.config/astral/themes"; }
static QString optionsFile() { return paths::home() + "/.config/astral/astral.json"; }
static QString chosenFile() { return paths::home() + "/.config/astral/theme.json"; }
static QString styleFile() { return paths::configDir() + "/desktoptheme.json"; }
static QString colorsFile() { return paths::configDir() + "/colors/Colors.json"; }

static QJsonObject readJson(const QString &file)
{
    QFile f(file);
    return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
}
// Changes some of a settings file, and leaves the rest as it is.
static bool changeJson(const QString &file, const QJsonObject &with)
{
    QJsonObject o = readJson(file);
    for (auto i = with.begin(); i != with.end(); ++i) o[i.key()] = i.value();
    QDir().mkpath(QFileInfo(file).absolutePath());
    QSaveFile f(file);
    return f.open(QIODevice::WriteOnly) && f.write(QJsonDocument(o).toJson()) > 0 && f.commit();
}

// ── Themes ──────────────────────────────────────────────────────────────────
// A picture the manifest names: in the theme's own folder and nowhere else.
static QString pictureIn(const QString &dir, const QString &name, QString *error)
{
    static const QStringList kinds = {"png", "jpg", "jpeg", "webp"};
    if (name.isEmpty()) return {};
    const QFileInfo f(dir + "/" + name);
    const QString root = QFileInfo(dir).canonicalFilePath() + "/";
    if (QDir::isAbsolutePath(name) || name.contains(':') || name.contains('\\')) *error = u"“%1” has to be a name inside the theme's folder"_s.arg(name);
    else if (!kinds.contains(f.suffix().toLower())) *error = u"“%1” isn't a png, jpg or webp picture"_s.arg(name);
    else if (!f.isFile()) *error = u"“%1” isn't in the theme's folder"_s.arg(name);
    else if (!f.canonicalFilePath().startsWith(root, Qt::CaseInsensitive)) *error = u"“%1” is outside the theme's folder"_s.arg(name);
    else if (f.size() > 64 * 1024 * 1024) *error = u"“%1” is over 64 MB"_s.arg(name);
    else if (!QImageReader(f.filePath()).size().isValid()) *error = u"“%1” can't be read as a picture"_s.arg(name);
    else return f.canonicalFilePath();
    return {};
}

control::Theme control::readTheme(const QString &dir, const QStringList &styles)
{
    static const QRegularExpression colour("^#[0-9a-fA-F]{6}$"), word("^[a-z0-9_-]{1,40}$"), role("^[a-z_]{2,40}$");
    static const QStringList schemes = {"tonal-spot", "content", "fidelity", "vibrant", "expressive", "fruit-salad", "rainbow", "neutral", "monochrome", "smart"};
    Theme t;
    t.dir = dir;
    t.id = QFileInfo(dir).fileName().toLower();
    QFile f(dir + "/theme.json");
    QJsonParseError e;
    if (!word.match(t.id).hasMatch()) { t.error = "The folder's name may only have the letters a–z, digits, - and _"; return t; }
    if (f.size() > 256 * 1024 || !f.open(QIODevice::ReadOnly)) { t.error = "theme.json is missing or can't be read"; return t; }
    const QByteArray data = f.readAll();
    const QJsonDocument doc = QJsonDocument::fromJson(data, &e);
    if (!doc.isObject()) { t.error = u"theme.json, line %1: %2"_s.arg(data.left(e.offset).count('\n') + 1).arg(e.errorString()); return t; }
    const QJsonObject o = doc.object();
    const auto text = [&](const char *key, int most) { return o[QLatin1String(key)].toString().simplified().left(most); };
    if (o["format"].toInt(1) > FORMAT) { t.error = "It was made for a newer version of Astral"; return t; }

    const QString name = text("name", 40), style = text("style", 40), lock = text("lock", 40), effect = text("effect", 20), mode = text("mode", 10), scheme = text("scheme", 20), accent = text("accent", 7);
    if (name.isEmpty()) t.error = "It has no “name”";
    else if (!style.isEmpty() && !styles.contains(style)) t.error = u"There's no style “%1”. There are: %2"_s.arg(style, styles.join(", "));
    else if (!lock.isEmpty() && !word.match(lock).hasMatch()) t.error = "“lock” isn't the name of a lock screen";
    else if (!effect.isEmpty() && !QStringList{"off", "subtle", "strong"}.contains(effect)) t.error = "“effect” has to be off, subtle or strong";
    else if (!mode.isEmpty() && mode != "dark" && mode != "light") t.error = "“mode” has to be dark or light";
    else if (!scheme.isEmpty() && !schemes.contains(scheme)) t.error = "“scheme” has to be one of " + schemes.join(", ");
    else if (!accent.isEmpty() && !colour.match(accent).hasMatch()) t.error = "“accent” has to be a colour like #ff5449";
    if (!t.error.isEmpty()) return t;

    // Its wallpaper: in its folder, or by name one that came with Astral.
    const QString wall = text("wallpaper", 120);
    QString wallpaper;
    if (!wall.isEmpty()) {
        const QString ours = paths::home() + "/Pictures/wallpapers/" + wall;
        if (!QFileInfo(dir + "/" + wall).exists() && !wall.contains('/') && !wall.contains('\\') && QFileInfo(ours).isFile()) wallpaper = ours;
        else wallpaper = pictureIn(dir, wall, &t.error);
    }
    QString preview = t.error.isEmpty() ? pictureIn(dir, text("preview", 120), &t.error) : QString();
    if (preview.isEmpty()) preview = wallpaper;
    QVariantMap colors;
    const QJsonObject given = o["colors"].toObject();
    for (auto i = given.begin(); i != given.end() && t.error.isEmpty(); ++i) {
        if (!role.match(i.key()).hasMatch() || !colour.match(i.value().toString()).hasMatch()) t.error = u"“colors”: “%1” has to be a colour like #ff5449"_s.arg(i.key().left(40));
        colors[i.key()] = i.value().toString();
    }
    if (t.error.isEmpty() && !colors.isEmpty() && !QFileInfo(dir + "/" + wall).isFile()) t.error = "“colors” needs a wallpaper in the theme's own folder";
    if (!t.error.isEmpty()) return t;

    t.about = {{"id", t.id}, {"name", name}, {"tagline", text("tagline", 80)}, {"description", text("description", 600)}, {"author", text("author", 60)},
               {"icon", word.match(text("icon", 40)).hasMatch() ? text("icon", 40) : "palette"}, {"font", text("font", 60)}, {"accent", accent.isEmpty() ? colors.value("primary").toString() : accent},
               {"style", style}, {"lock", lock}, {"effect", effect.isEmpty() ? "subtle" : effect}, {"mode", mode.isEmpty() ? "dark" : mode}, {"scheme", scheme.isEmpty() ? "smart" : scheme},
               {"contrast", qBound(-1.0, o["contrast"].toDouble(0.2), 1.0)}, {"wallpaper", wallpaper}, {"colors", colors}, {"order", o["order"].toInt(1000)},
               {"preview", preview.isEmpty() ? QString() : QUrl::fromLocalFile(preview).toString() + "?" + QString::number(QFileInfo(preview).lastModified().toMSecsSinceEpoch())}};
    return t;
}

void ControlBackend::readThemes()
{
    // The styles this version of the shell can draw, from the shell itself.
    m_styles.clear();
    QFile f(paths::configDir() + "/services/DesktopTheme.qml");
    if (f.open(QIODevice::ReadOnly)) {
        static const QRegularExpression id("^            id: \"([a-z0-9_-]+)\",\\r?$", QRegularExpression::MultilineOption);
        for (const auto &m : id.globalMatch(QString::fromUtf8(f.readAll()))) m_styles << m.captured(1);
    }
    m_themes.clear();
    QStringList have;
    for (const bool mine : {false, true}) {
        const QDir root(mine ? userDir() : bundledDir());
        for (const QString &n : root.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
            control::Theme t = control::readTheme(root.filePath(n), m_styles);
            t.mine = mine;
            t.about["mine"] = mine;
            if (t.error.isEmpty() && have.contains(t.id)) t.error = "Astral already has a theme with this folder's name";
            if (!t.error.isEmpty()) qWarning() << "theme" << t.dir << t.error;
            have << t.id;
            m_themes << t;
        }
    }
    std::stable_sort(m_themes.begin(), m_themes.end(), [](const auto &a, const auto &b) {
        if (a.mine != b.mine) return b.mine; // yours after ours
        const int x = a.about["order"].toInt(), y = b.about["order"].toInt();
        return x != y ? x < y : a.about["name"].toString().localeAwareCompare(b.about["name"].toString()) < 0;
    });
    emit themesChanged();
    readCurrent();
}
QVariantList ControlBackend::themes() const
{
    QVariantList l;
    for (const auto &t : m_themes) if (t.error.isEmpty()) l << t.about;
    return l;
}
QVariantList ControlBackend::broken() const
{
    QVariantList l;
    for (const auto &t : m_themes) if (!t.error.isEmpty()) l << QVariantMap{{"name", t.id}, {"error", t.error}};
    return l;
}
// The one chosen here; or, when the style was changed in the shell since, the
// theme that has that style.
void ControlBackend::readCurrent()
{
    const QString style = readJson(styleFile())["theme"].toString(), chosen = readJson(chosenFile())["theme"].toString();
    QString now;
    for (const auto &t : std::as_const(m_themes))
        if (t.error.isEmpty() && t.about["style"].toString() == style && (now.isEmpty() || t.id == chosen)) now = t.id;
    if (now != m_current) { m_current = now; emit currentChanged(); }
}
void ControlBackend::readColors()
{
    const QVariantMap c = readJson(colorsFile()).toVariantMap();
    if (c.isEmpty() || c == m_colors) return;
    m_fade.stop();
    m_fade.disconnect(this);
    if (m_colors.isEmpty()) { m_colors = c; emit colorsChanged(); return; }
    connect(&m_fade, &QVariantAnimation::valueChanged, this, [this, from = m_colors, c](const QVariant &v) {
        const float x = v.toFloat();
        for (auto i = c.begin(); i != c.end(); ++i) {
            const QColor a(from.value(i.key(), i.value()).toString()), b(i.value().toString());
            m_colors[i.key()] = x >= 1 ? i.value().toString() : QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * x, a.greenF() + (b.greenF() - a.greenF()) * x, a.blueF() + (b.blueF() - a.blueF()) * x).name();
        }
        emit colorsChanged();
        for (QObject *w : std::as_const(m_windows)) dress(w);
    });
    m_fade.setStartValue(0.f);
    m_fade.setEndValue(1.f);
    m_fade.setDuration(600);
    m_fade.setEasingCurve(QEasingCurve::InOutQuad);
    m_fade.start();
}

void ControlBackend::apply(const QString &id)
{
    if (!m_applying.isEmpty()) return;
    const auto t = std::find_if(m_themes.cbegin(), m_themes.cend(), [&](const auto &x) { return x.id == id && x.error.isEmpty(); });
    if (t == m_themes.cend()) return;
    const QVariantMap a = t->about;
    m_applying = id;
    emit applyingChanged();

    const QString style = a["style"].toString(), lock = a["lock"].toString();
    QJsonObject s{{"theme", style}, {"screenEffect", a["effect"].toString()}, {"matchLock", lock.isEmpty()}};
    if (!style.isEmpty()) s["lastTheme"] = style;
    bool ok = changeJson(paths::configDir() + "/palette.json", {{"mode", a["mode"].toString()}, {"scheme", "scheme-" + a["scheme"].toString()}, {"contrast", a["contrast"].toDouble()}});
    if (!lock.isEmpty()) ok &= changeJson(paths::configDir() + "/lockscreen.json", {{"active", QJsonArray{lock}}, {"shuffle", false}});
    ok &= changeJson(styleFile(), s);
    ok &= changeJson(chosenFile(), {{"theme", id}});
    if (!ok) { applied("Couldn't write Astral's settings"); return; }

    QFile link(paths::cacheDir() + "/current_wallpaper_source.link");
    QString picture = link.open(QIODevice::ReadOnly) ? paths::toNative(QString::fromUtf8(link.readAll()).trimmed()) : QString();
    const QString wall = a["wallpaper"].toString();
    if (!wall.isEmpty() && !m_options["keepWallpaper"].toBool()) {
        picture = wall;
        if (wall.startsWith(QFileInfo(t->dir).canonicalFilePath() + "/", Qt::CaseInsensitive)) {
            // Beside the other wallpapers, under a name of its own: the picker
            // finds it there, and it outlives the theme's folder.
            const QString walls = paths::home() + "/Pictures/wallpapers", name = id + "-" + QFileInfo(wall).fileName().toLower();
            picture = walls + "/" + name;
            QDir().mkpath(walls);
            const QFileInfo old(picture);
            if (!old.exists() || old.size() != QFileInfo(wall).size() || old.lastModified() < QFileInfo(wall).lastModified()) {
                QFile::remove(picture);
                if (!QFile::copy(wall, picture)) { applied("Couldn't copy the theme's wallpaper"); return; }
            }
            // Its exact colours, where matugen takes them from (wallpaper-apply).
            const QString own = paths::home() + "/.config/matugen/overrides/" + name + ".json";
            const QVariantMap given = a["colors"].toMap();
            QFile::remove(own);
            if (!given.isEmpty()) {
                QJsonObject roles;
                for (auto i = given.begin(); i != given.end(); ++i) {
                    const QJsonObject c{{"color", i.value().toString()}};
                    roles[i.key()] = QJsonObject{{"default", c}, {"dark", c}, {"light", c}};
                }
                changeJson(own, {{"colors", roles}});
            }
        }
    }
    if (picture.isEmpty() || !QFileInfo(picture).isFile()) { applied(); return; }
    recolour(picture);
}
void ControlBackend::recolour(const QString &picture)
{
    if (m_state == "on") { // the shell changes over with its own transition
        const qint64 before = QFileInfo(colorsFile()).lastModified().toMSecsSinceEpoch();
        ask({{"do", "ipc"}, {"args", QJsonArray{"call", "wallpaper", "set", paths::toQml(picture)}}}, [this, before](bool ok, const QJsonObject &r) {
            if (!ok || !r["ok"].toBool()) { applied("The desktop didn't take the wallpaper"); return; }
            auto *t = new QTimer(this);
            connect(t, &QTimer::timeout, this, [this, t, before, tries = 0]() mutable {
                if (QFileInfo(colorsFile()).lastModified().toMSecsSinceEpoch() == before && ++tries < 60) return;
                t->deleteLater();
                applied(tries < 60 ? QString() : u"The colours are taking a while"_s);
            });
            t->start(200);
        });
        return;
    }
    auto *p = new QProcess(this);
    QString program;
    QStringList args;
    resolveCommand({"sh", paths::configDir() + "/scripts/wallpaper-apply", picture}, &program, &args);
    p->setProcessEnvironment(childEnvironment({}, false));
    p->setProcessChannelMode(QProcess::MergedChannels);
    hideConsole(*p);
    connect(p, &QProcess::errorOccurred, this, [this, p](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart) return;
        p->deleteLater();
        applied("Couldn't make the theme's colours");
    });
    connect(p, &QProcess::finished, this, [this, p](int code) {
        p->deleteLater();
        if (code) qWarning() << "wallpaper-apply:" << code << p->readAll().right(600);
        applied(code ? u"Couldn't make the theme's colours"_s : QString());
    });
    QTimer::singleShot(60000, p, &QProcess::kill);
    p->start(program, args);
}
void ControlBackend::applied(const QString &trouble)
{
    m_applying.clear();
    readCurrent();
    readColors();
    emit applyingChanged();
    if (!trouble.isEmpty()) emit said(trouble, true);
}

// ── Adding and removing ─────────────────────────────────────────────────────
void ControlBackend::addThemes(const QVariantList &urls)
{
    for (const QVariant &u : urls) {
        const QString p = u.toUrl().isLocalFile() ? u.toUrl().toLocalFile() : QString();
        if (p.isEmpty()) emit said("Only files and folders from this PC can be added", true);
        else addOne(p);
    }
}
void ControlBackend::addOne(const QString &path)
{
    const QFileInfo f(path);
    if (f.isDir()) { addFolder(path); return; }
    if (f.fileName().compare("theme.json", Qt::CaseInsensitive) == 0) { addFolder(f.absolutePath()); return; }
    if (f.suffix().compare("zip", Qt::CaseInsensitive) != 0) { emit said("A theme is a folder with a theme.json in it, or a zip of one", true); return; }
    if (f.size() > 200 * 1024 * 1024) { emit said("That zip is over 200 MB: too big for a theme", true); return; }
    // Unpacked out of the way (Windows' own tar keeps to the folder it's
    // given), and only what a theme is made of is copied from there.
    auto tmp = std::make_shared<QTemporaryDir>();
    // A zip without a folder inside is called what the zip is.
    const QString inside = tmp->path() + "/" + f.completeBaseName();
    if (!tmp->isValid() || !QDir().mkpath(inside)) { emit said("Couldn't unpack that zip", true); return; }
    auto *p = new QProcess(this);
    hideConsole(*p);
    connect(p, &QProcess::errorOccurred, this, [this, p](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart) return;
        p->deleteLater();
        emit said("Couldn't unpack that zip", true);
    });
    connect(p, &QProcess::finished, this, [this, p, tmp, inside](int code, QProcess::ExitStatus how) {
        p->deleteLater();
        if (code || how != QProcess::NormalExit) { emit said("Couldn't unpack that zip", true); return; }
        const QStringList dirs = QDir(inside).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        if (QFileInfo(inside + "/theme.json").isFile()) { addFolder(inside); return; }
        bool any = false;
        for (const QString &d : dirs)
            if (QFileInfo(inside + "/" + d + "/theme.json").isFile()) { addFolder(inside + "/" + d); any = true; }
        if (!any) emit said("There's no theme.json in that zip", true);
    });
    QTimer::singleShot(60000, p, &QProcess::kill);
#ifdef Q_OS_WIN
    const QString tar = qEnvironmentVariable("SystemRoot", "C:/Windows") + "/System32/tar.exe";
#else
    const QString tar = "bsdtar";
#endif
    p->start(tar, {"-xf", QDir::toNativeSeparators(path), "-C", QDir::toNativeSeparators(inside)});
}
void ControlBackend::addFolder(const QString &from)
{
    static const QRegularExpression odd("[^a-z0-9_-]+");
    const QJsonObject o = readJson(from + "/theme.json");
    QString id = QFileInfo(from).fileName().toLower().replace(odd, "-").left(40);
    while (id.startsWith('-')) id.remove(0, 1);
    if (id.isEmpty()) id = "theme";
    if (QFileInfo(bundledDir() + "/" + id).exists()) { emit said(u"Astral already has a theme called “%1”: give the folder another name"_s.arg(id), true); return; }
    const QString to = userDir() + "/" + id;
    if (QFileInfo(from).canonicalFilePath() == QFileInfo(to).canonicalFilePath() && QFileInfo(to).exists()) { emit added(id); return; }
    // Checked where it is copied to: under its final name, with only what's copied.
    const QString draft = userDir() + "/.new/" + id;
    QDir(userDir() + "/.new").removeRecursively();
    QDir().mkpath(draft);
    QStringList parts{"theme.json"};
    for (const char *k : {"wallpaper", "preview"}) {
        QString ignore;
        const QString name = o[QLatin1String(k)].toString();
        if (!pictureIn(from, name, &ignore).isEmpty() && !parts.contains(name)) parts << name;
    }
    for (const QString &n : std::as_const(parts)) {
        QDir().mkpath(QFileInfo(draft + "/" + n).absolutePath());
        QFile::copy(from + "/" + n, draft + "/" + n);
    }
    const control::Theme t = control::readTheme(draft, m_styles);
    if (!t.error.isEmpty()) {
        QDir(userDir() + "/.new").removeRecursively();
        emit said(u"“%1” can't be added. %2"_s.arg(id, t.error), true);
        return;
    }
    if (QFileInfo(to).exists() && !QFile::moveToTrash(to)) { emit said("Couldn't replace the older version of that theme", true); return; }
    const bool ok = QDir().rename(draft, to);
    QDir(userDir() + "/.new").removeRecursively();
    if (!ok) { emit said("Couldn't put the theme in place", true); return; }
    m_themesSeen.clear();
    look();
    emit said(u"“%1” added"_s.arg(t.about["name"].toString()), false);
    emit added(id);
}
void ControlBackend::removeTheme(const QString &id)
{
    for (const auto &t : std::as_const(m_themes)) {
        if (t.id != id || !t.mine) continue;
        const QString name = t.about.value("name", id).toString(), dir = t.dir;
        if (!QFile::moveToTrash(dir)) { emit said(u"Couldn't remove “%1”"_s.arg(name), true); return; }
        m_themesSeen.clear();
        look();
        emit said(u"“%1” is in the Recycle Bin"_s.arg(name), false);
        return;
    }
}
void ControlBackend::openThemesFolder()
{
    QDir().mkpath(userDir());
    QDesktopServices::openUrl(QUrl::fromLocalFile(userDir()));
}
void ControlBackend::chooseTheme()
{
#ifdef Q_OS_WIN
    IFileOpenDialog *d = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)))) return;
    const COMDLG_FILTERSPEC kinds[] = {{L"Astral themes (zip, theme.json)", L"*.zip;theme.json"}};
    d->SetFileTypes(1, kinds);
    d->SetTitle(L"Add a theme");
    d->SetOkButtonLabel(L"Add");
    const auto *w = m_windows.isEmpty() ? nullptr : qobject_cast<QWindow *>(m_windows.first());
    IShellItem *i = nullptr;
    PWSTR path = nullptr;
    if (SUCCEEDED(d->Show(w ? HWND(w->winId()) : nullptr)) && SUCCEEDED(d->GetResult(&i)) && SUCCEEDED(i->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
        const QString p = QString::fromWCharArray(path);
        CoTaskMemFree(path);
        addOne(p);
    }
    if (i) i->Release();
    d->Release();
#endif
}

// ── On and off ──────────────────────────────────────────────────────────────
bool ControlBackend::installed() const { return QFileInfo(paths::configDir() + "/shell.qml").isFile(); }

void ControlBackend::ask(const QJsonObject &request, std::function<void(bool, const QJsonObject &)> then)
{
    auto *s = new QLocalSocket(this);
    auto answered = std::make_shared<bool>(false);
    const auto finish = [s, answered, then](bool ok, const QJsonObject &r) {
        if (*answered) return;
        *answered = true;
        s->deleteLater();
        if (then) then(ok, r);
    };
    connect(s, &QLocalSocket::connected, s, [s, request] { s->write(QJsonDocument(request).toJson(QJsonDocument::Compact) + "\n"); });
    connect(s, &QLocalSocket::readyRead, s, [s, finish] { if (s->canReadLine()) finish(true, QJsonDocument::fromJson(s->readLine()).object()); });
    connect(s, &QLocalSocket::errorOccurred, s, [finish] { finish(false, {}); });
    QTimer::singleShot(5000, s, [finish] { finish(false, {}); });
    s->connectToServer(paths::pipeName("shell"));
}
void ControlBackend::setState(const QString &s)
{
    if (s == m_state) return;
    m_state = s;
    m_since = QDateTime::currentDateTime();
    emit stateChanged();
}
void ControlBackend::turnOn()
{
    if (m_state != "off") return;
    QProcess p;
    p.setProgram(paths::appDir() + "/astral.exe");
#ifndef Q_OS_WIN
    p.setProgram(QCoreApplication::applicationFilePath());
#endif
    p.setWorkingDirectory(paths::appDir());
    QProcessEnvironment e = QProcessEnvironment::systemEnvironment();
    for (const char *k : {"QT_SCALE_FACTOR", "QT_ENABLE_HIGHDPI_SCALING", "QML_XHR_ALLOW_FILE_READ", "QML_XHR_ALLOW_FILE_WRITE"}) e.remove(k); // ours, not its
    p.setProcessEnvironment(e);
    if (!p.startDetached()) { emit said("astral.exe couldn't be started", true); return; }
    m_answered = false;
    setState("starting");
}
void ControlBackend::turnOff()
{
    if (m_state != "on") return;
    setState("stopping");
    ask({{"do", "quit"}});
}
void ControlBackend::forceOff()
{
    if (m_state != "stuck") return;
#ifdef Q_OS_WIN
    // End it as if it meant to go, so that its guard doesn't start it again;
    // then undo what it can't any more.
    const HANDLE pipe = CreateFileW(LPCWSTR((u"\\\\.\\pipe\\"_s + paths::pipeName("shell")).utf16()), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
    ULONG pid = 0;
    if (pipe != INVALID_HANDLE_VALUE) { GetNamedPipeServerProcessId(pipe, &pid); CloseHandle(pipe); }
    const HANDLE h = pid ? OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid) : nullptr;
    wchar_t name[1024];
    DWORD n = 1024;
    if (!h || !QueryFullProcessImageNameW(h, 0, name, &n) || QFileInfo(QString::fromWCharArray(name)).fileName().compare("astral.exe", Qt::CaseInsensitive)) {
        if (h) CloseHandle(h);
        emit said("Couldn't find the program to end. Signing out ends it", true);
        return;
    }
    const HANDLE meant = CreateEventW(nullptr, TRUE, FALSE, (L"Local\\AstralClean-" + std::to_wstring(pid)).c_str());
    SetEvent(meant);
    TerminateProcess(h, 1);
    WaitForSingleObject(h, 5000);
    CloseHandle(h);
    CloseHandle(meant);
    QProcess::startDetached(paths::appDir() + "/astral.exe", {"--restore-windows"});
    setState("stopping");
#endif
}
void ControlBackend::look()
{
    // The shell holds its name for as long as it lives, and answers once it's up.
    const bool alive = platform::nameHeld(paths::pipeName("shell"));
    const qint64 for_ = m_since.isValid() ? m_since.msecsTo(QDateTime::currentDateTime()) : 0;
    if (!alive) {
        m_answered = false;
        if (m_state == "starting") {
            if (for_ > 8000) { setState("off"); emit said("Astral didn't start. Its log is .cache\\astral\\shell.log in your home folder", true); }
        } else setState("off");
    } else if (m_state == "stopping") {
        if (for_ > 15000) setState("stuck");
    } else if (m_state != "stuck") {
        if (m_answered) setState("on");
        else {
            if (m_state == "starting" && for_ > 90000) { setState("stuck"); return; }
            setState("starting");
            if (!m_asking) {
                m_asking = true;
                ask({{"do", "status"}}, [this](bool ok, const QJsonObject &) { m_asking = false; if (ok) { m_answered = true; look(); } });
            }
        }
    }

    const auto changed = [this](const QString &file) {
        const qint64 t = QFileInfo(file).lastModified().toMSecsSinceEpoch();
        return std::exchange(m_seen[file], t) != t;
    };
    const bool chosen = changed(chosenFile());
    if ((changed(styleFile()) || chosen) && m_applying.isEmpty()) readCurrent();
    if (changed(colorsFile())) readColors();
    if (changed(optionsFile())) readOptions();
    QByteArray seen;
    for (const QString &root : {bundledDir(), userDir()})
        for (const QFileInfo &d : QDir(root).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name))
            seen += d.fileName().toUtf8() + QByteArray::number(d.lastModified().toMSecsSinceEpoch()) + QByteArray::number(QFileInfo(d.filePath() + "/theme.json").lastModified().toMSecsSinceEpoch());
    seen += 'x';
    if (seen != m_themesSeen) { m_themesSeen = seen; readThemes(); }
}

// ── Options ─────────────────────────────────────────────────────────────────
#ifdef Q_OS_WIN
static const wchar_t *RUN = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
#endif
void ControlBackend::readOptions()
{
    const QJsonObject o = readJson(optionsFile());
    QVariantMap m{{"hideWindowsUi", o["hideWindowsUi"].toBool(true)}, {"windowsTheme", o["windowsTheme"].toBool(true)}, {"bootAnimation", o["bootAnimation"].toBool(true)}, {"keepWallpaper", o["keepWallpaper"].toBool(false)}};
#ifdef Q_OS_WIN
    m["autostart"] = platform::startsWithWindows();
#endif
    if (m == m_options) return;
    m_options = m;
    emit optionsChanged();
}
void ControlBackend::setOption(const QString &key, const QVariant &value)
{
    if (!m_options.contains(key)) return;
    bool ok = true;
    if (key != "autostart") ok = changeJson(optionsFile(), {{key, value.toBool()}});
#ifdef Q_OS_WIN
    else if (value.toBool()) {
        const QString line = "\"" + QDir::toNativeSeparators(paths::appDir() + "/astral.exe") + "\"";
        ok = RegSetKeyValueW(HKEY_CURRENT_USER, RUN, L"Astral", REG_SZ, line.utf16(), DWORD((line.size() + 1) * 2)) == ERROR_SUCCESS;
    } else ok = RegDeleteKeyValueW(HKEY_CURRENT_USER, RUN, L"Astral") == ERROR_SUCCESS;
#endif
    readOptions();
    if (!ok) emit said("Couldn't save that", true);
    else emit optionsChanged(); // the switch shows what is, whatever was clicked
}

// ── The window ──────────────────────────────────────────────────────────────
void ControlBackend::dress(QObject *window)
{
    auto *w = qobject_cast<QWindow *>(window);
    if (!w) return;
    if (!m_windows.contains(window)) {
        m_windows << window;
        connect(window, &QObject::destroyed, this, [this, window] { m_windows.removeAll(window); });
    }
#ifdef Q_OS_WIN
    const HWND h = HWND(w->winId());
    const auto rgb = [](const QColor &c) { return RGB(c.red(), c.green(), c.blue()); };
    const COLORREF back = rgb(QColor(m_colors.value("surface_container_lowest", "#0e0707").toString())), text = rgb(QColor(m_colors.value("on_surface_variant", "#dcc3bf").toString()));
    const BOOL dark = m_colors.isEmpty() || QColor(m_colors["background"].toString()).lightness() < 128;
    DwmSetWindowAttribute(h, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof dark);
    DwmSetWindowAttribute(h, DWMWA_CAPTION_COLOR, &back, sizeof back);
    DwmSetWindowAttribute(h, DWMWA_TEXT_COLOR, &text, sizeof text);
    for (const auto &[which, size] : {std::pair{ICON_SMALL, SM_CXSMICON}, std::pair{ICON_BIG, SM_CXICON}})
        if (const HANDLE i = LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(size), GetSystemMetrics(size), LR_SHARED)) SendMessageW(h, WM_SETICON, which, LPARAM(i));
#endif
}

ControlBackend::ControlBackend(QObject *parent) : QObject(parent)
{
    readOptions();
    look();
    connect(&m_tick, &QTimer::timeout, this, &ControlBackend::look);
    m_tick.start(600);
}

static QPointer<QWindow> s_window;
QByteArray control::show()
{
    if (!s_window) return "{\"ok\":false}\n";
    if (s_window->windowState() == Qt::WindowMinimized) s_window->showNormal();
    s_window->show();
    s_window->raise();
    s_window->requestActivate();
    return "{\"ok\":true}\n";
}

int control::run(QGuiApplication &app)
{
    app.setApplicationName("astral-control");
    app.setApplicationDisplayName("Astral Control");
    app.setQuitOnLastWindowClosed(true);
    ControlBackend backend;
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("Backend", &backend);
    engine.load(QUrl("qrc:/astral/qml/control/Control.qml"));
    if (engine.rootObjects().isEmpty()) return 3;
    s_window = qobject_cast<QWindow *>(engine.rootObjects().first());
    return app.exec();
}
