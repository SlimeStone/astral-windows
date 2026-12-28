#include "files.h"
#include "icons.h"
#include "paths.h"
#include "platform.h"
#include <QClipboard>
#include <QCollator>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QMimeData>
#include <QMimeDatabase>
#include <QPainter>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QSvgRenderer>
#include <QThread>
#include <QThreadPool>
#ifdef Q_OS_WIN
#include "win.h"
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <shobjidl.h>
#endif
using namespace files;

FilesBackend *FilesBackend::s_self = nullptr;
static bool special(const QString &p) { return p == "recent:" || p == "starred:" || p == "trash:"; }
static QString config() { return paths::home() + "/.config/astral/files.json"; }

// ── What a file looks like ──────────────────────────────────────────────────
static QString folderIcon(const QString &path)
{
    static const QHash<QString, QString> known = [] {
        QHash<QString, QString> h;
        const auto add = [&](QStandardPaths::StandardLocation l, const char *icon) { for (const QString &p : QStandardPaths::standardLocations(l)) if (!h.contains(p.toLower())) h[p.toLower()] = icon; };
        h[QDir::homePath().toLower()] = "user-home";
        add(QStandardPaths::DesktopLocation, "user-desktop");
        add(QStandardPaths::DocumentsLocation, "folder-documents");
        add(QStandardPaths::DownloadLocation, "folder-download");
        add(QStandardPaths::MusicLocation, "folder-music");
        add(QStandardPaths::PicturesLocation, "folder-pictures");
        add(QStandardPaths::MoviesLocation, "folder-videos");
        return h;
    }();
    return known.value(path.toLower(), "folder");
}
static QString iconFor(const QFileInfo &f)
{
    if (f.isDir()) return folderIcon(f.absoluteFilePath());
    const QString suffix = f.suffix().toLower();
#ifdef Q_OS_WIN
    if (suffix == "exe" || suffix == "lnk" || suffix == "url" || suffix == "msc" || suffix == "appref-ms") return "own:" + f.absoluteFilePath(); // these bring one
#endif
    static thread_local QHash<QString, QString> seen; // by extension: looking a type up is slow
    const QString key = suffix.isEmpty() ? f.fileName().toLower() : suffix;
    if (const auto it = seen.constFind(key); it != seen.constEnd()) return *it;
    static const QMimeDatabase db;
    const QMimeType t = db.mimeTypeForFile(f.fileName(), QMimeDatabase::MatchExtension);
    QStringList tries{t.iconName(), t.genericIconName()};
    for (const QString &a : t.allAncestors()) tries << QString(a).replace('/', '-');
    const QString family = t.name().section('/', 0, 0);
    tries << family + "-x-generic";
    QString icon = "text-x-generic";
    for (const QString &n : std::as_const(tries))
        if (n != "application-octet-stream" && !icons::find(n, 48).isEmpty()) { icon = n; break; }
    seen.insert(key, icon);
    return icon;
}
static bool hasPicture(const QFileInfo &f)
{
    static const QSet<QString> kinds = {"png", "jpg", "jpeg", "gif", "webp", "bmp", "svg", "ico", "tif", "tiff", "avif", "jfif",
#ifdef Q_OS_WIN
        "heic", "mp4", "mkv", "webm", "mov", "avi", "wmv", "m4v", "pdf", "psd",
#endif
    };
    return f.isFile() && kinds.contains(f.suffix().toLower());
}
static bool isHidden(const QFileInfo &f) { return f.fileName().startsWith('.') || f.isHidden(); }
static Item itemOf(const QFileInfo &f)
{
    Item i;
    i.name = f.fileName();
    i.path = f.absoluteFilePath();
    i.dir = f.isDir();
    i.hidden = isHidden(f);
    i.size = i.dir ? 0 : f.size();
    i.modified = f.lastModified().toMSecsSinceEpoch();
    i.icon = iconFor(f);
    i.picture = hasPicture(f);
#ifdef Q_OS_WIN
    if (i.name.endsWith(".lnk", Qt::CaseInsensitive)) i.name.chop(4);
#endif
    return i;
}
static int contents(const QString &dir)
{
    int n = 0;
    for (const auto &e : QDirListing(dir, QDirListing::IteratorFlag::ExcludeOther)) if (!isHidden(e.fileInfo())) ++n;
    return n;
}

// ── The trash ───────────────────────────────────────────────────────────────
#ifdef Q_OS_WIN
// $Recycle.Bin\<who>\$Rxxxxxx.ext is the file, $Ixxxxxx.ext what it was.
static QList<Item> trashed()
{
    QList<Item> out;
    for (const QFileInfo &drive : QDir::drives()) {
        if (GetDriveTypeW(LPCWSTR(drive.absoluteFilePath().utf16())) != DRIVE_FIXED) continue;
        const QDir bin(drive.absoluteFilePath() + "$Recycle.Bin");
        for (const QFileInfo &who : bin.entryInfoList(QDir::Dirs | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot)) {
            for (const QFileInfo &note : QDir(who.absoluteFilePath()).entryInfoList({"$I*"}, QDir::Files | QDir::Hidden | QDir::System)) {
                QFile f(note.absoluteFilePath());
                if (!f.open(QIODevice::ReadOnly)) continue;
                const QByteArray b = f.readAll();
                if (b.size() < 28) continue;
                const auto at = [&](int o) { qint64 v; memcpy(&v, b.constData() + o, 8); return v; };
                const int skip = at(0) == 2 ? 28 : 24;
                QString was = QString::fromUtf16(reinterpret_cast<const char16_t *>(b.constData() + skip), (b.size() - skip) / 2);
                was.truncate(qMax(0, was.indexOf(QChar(0)) < 0 ? int(was.size()) : int(was.indexOf(QChar(0)))));
                const QFileInfo real(who.absoluteFilePath() + "/$R" + note.fileName().mid(2));
                if (!real.exists() || was.isEmpty()) continue;
                Item i = itemOf(real);
                i.origin = QDir::fromNativeSeparators(was);
                i.name = i.origin.section('/', -1);
                i.modified = (at(16) - 116444736000000000LL) / 10000;
                i.size = at(8);
                if (!i.dir) i.icon = iconFor(QFileInfo(i.origin));
                out << i;
            }
        }
    }
    return out;
}
static QString noteOf(const QString &path) { const QFileInfo f(path); return f.absolutePath() + "/$I" + f.fileName().mid(2); }
#else
static QList<Item> trashed()
{
    QList<Item> out;
    const QString root = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/Trash/files";
    for (const QFileInfo &f : QDir(root).entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot)) out << itemOf(f);
    return out;
}
#endif
static QList<Item> recent()
{
    QList<Item> out;
#ifdef Q_OS_WIN
    const QFileInfoList l = QDir(qEnvironmentVariable("APPDATA") + "/Microsoft/Windows/Recent").entryInfoList({"*.lnk"}, QDir::Files, QDir::Time);
    QSet<QString> seen;
    for (const QFileInfo &f : l) {
        const QFileInfo to(f.symLinkTarget());
        if (to.filePath().isEmpty() || to.filePath().startsWith("//") || !to.isFile() || seen.contains(to.absoluteFilePath())) continue;
        seen << to.absoluteFilePath();
        Item i = itemOf(to);
        i.modified = f.lastModified().toMSecsSinceEpoch();
        out << i;
        if (out.size() >= 120) break;
    }
#endif
    return out;
}

// ── The listing ─────────────────────────────────────────────────────────────
FileModel::FileModel(QObject *parent) : QAbstractListModel(parent)
{
    m_soon.setSingleShot(true);
    m_soon.setInterval(150);
    connect(&m_soon, &QTimer::timeout, this, &FileModel::refresh);
    connect(&m_watch, &QFileSystemWatcher::directoryChanged, &m_soon, qOverload<>(&QTimer::start));
    connect(FilesBackend::get(), &FilesBackend::changed, this, [this](const QString &d) { if (d.isEmpty() || d == m_path || special(m_path) || !m_query.isEmpty()) m_soon.start(); });
    connect(FilesBackend::get(), &FilesBackend::starredChanged, this, [this] {
        if (m_path == "starred:") refresh();
        else if (count()) emit dataChanged(index(0), index(count() - 1), {Starred});
    });
}
QHash<int, QByteArray> FileModel::roleNames() const
{
    return {{Name, "name"}, {Path, "path"}, {IsDir, "isDir"}, {Icon, "icon"}, {Picture, "picture"}, {Size, "size"}, {Modified, "modified"}, {Starred, "starred"}, {Origin, "origin"}};
}
static QString sizeOf(const Item &i)
{
    if (!i.dir) return FilesBackend::get()->sizeText(double(i.size));
    return i.items < 0 ? QString() : i.items == 1 ? "1 item" : QString::number(i.items) + " items";
}
QVariant FileModel::data(const QModelIndex &at, int role) const
{
    if (at.row() < 0 || at.row() >= m_items.size()) return {};
    const Item &i = m_items[at.row()];
    switch (role) {
    case Name: return i.name;
    case Path: return i.path;
    case IsDir: return i.dir;
    case Icon: return i.icon;
    case Picture: return i.picture;
    case Size: return sizeOf(i);
    case Modified: return FilesBackend::get()->dateText(double(i.modified));
    case Starred: return FilesBackend::get()->starred().contains(i.path);
    case Origin: return i.origin;
    }
    return {};
}
QVariantMap FileModel::get(int row) const
{
    if (row < 0 || row >= m_items.size()) return {};
    const Item &i = m_items[row];
    return {{"name", i.name}, {"path", i.path}, {"isDir", i.dir}, {"icon", i.icon}, {"picture", i.picture}, {"size", sizeOf(i)}, {"bytes", double(i.size)}, {"items", i.items},
        {"modified", FilesBackend::get()->dateText(double(i.modified))}, {"starred", FilesBackend::get()->starred().contains(i.path)}, {"origin", i.origin}};
}
int FileModel::indexOf(const QString &p) const
{
    for (int i = 0; i < m_items.size(); ++i) if (m_items[i].path == p) return i;
    return -1;
}
void FileModel::setPath(const QString &p)
{
    if (p == m_path && m_query.isEmpty()) return;
    m_path = p;
    m_query.clear();
    if (!m_items.isEmpty()) { beginResetModel(); m_items.clear(); endResetModel(); emit countChanged(); }
    emit pathChanged();
    refresh();
}
void FileModel::setQuery(const QString &q)
{
    if (q == m_query) return;
    m_query = q;
    emit pathChanged();
    refresh();
}
static void order(QList<Item> &l, const QString &by, bool down, const QString &path)
{
    QCollator c;
    c.setNumericMode(true);
    c.setCaseSensitivity(Qt::CaseInsensitive);
    const bool newest = by == "name" && !down && (path == "recent:" || path == "trash:"); // those start with the latest
    std::stable_sort(l.begin(), l.end(), [&](const Item &a, const Item &b) {
        if (newest) return a.modified > b.modified;
        const Item &x = down ? b : a, &y = down ? a : b;
        if (by == "size" && x.dir != y.dir) return x.dir;
        if (by == "size" && (x.dir ? x.items != y.items : x.size != y.size)) return x.dir ? x.items < y.items : x.size < y.size;
        if (by == "modified" && x.modified != y.modified) return x.modified > y.modified;
        return c.compare(x.name, y.name) < 0;
    });
}
void FileModel::arrange()
{
    if (m_items.isEmpty()) return;
    beginResetModel();
    order(m_items, m_sort, m_descending, m_path);
    endResetModel();
    emit listed();
}
void FileModel::put(QList<Item> items)
{
    beginResetModel();
    m_items = std::move(items);
    endResetModel();
    emit countChanged();
    emit listed();
}
void FileModel::refresh()
{
    if (m_path.isEmpty()) return;
    const int run = ++*m_run;
    const auto current = m_run;
    if (!m_watch.directories().isEmpty()) m_watch.removePaths(m_watch.directories());
    if (!special(m_path) && m_query.isEmpty()) m_watch.addPath(m_path);
    m_error.clear();
    m_loading = true;
    emit loadingChanged();
    const QStringList stars = FilesBackend::get()->starred();
    QPointer<FileModel> self = this;
    QThreadPool::globalInstance()->start([=, path = m_path, query = m_query, by = m_sort, down = m_descending, hidden = m_hidden] {
        QList<Item> out;
        QString error;
        const auto stale = [&] { return *current != run; };
        const auto deliver = [&](bool last) {
            order(out, by, down, path);
            QMetaObject::invokeMethod(qApp, [self, current, run, out, error, last] {
                if (!self || *current != run) return;
                self->m_error = error;
                if (last) self->m_loading = false;
                self->put(out);
                if (last) emit self->loadingChanged();
            });
        };
        if (!query.isEmpty()) {
            // Everywhere below the folder (home, for the special ones), a level at a time.
            QElapsedTimer shown; shown.start();
            QStringList level{special(path) ? QDir::homePath() : path};
            for (int depth = 0; depth < 12 && !level.isEmpty() && out.size() < 500 && !stale(); ++depth) {
                QStringList next;
                for (const QString &d : std::as_const(level)) {
                    if (stale()) return;
                    for (const auto &e : QDirListing(d, QDirListing::IteratorFlag::IncludeHidden)) {
                        const QFileInfo f = e.fileInfo();
                        if (!hidden && isHidden(f)) continue;
                        if (f.fileName().contains(query, Qt::CaseInsensitive)) out << itemOf(f);
                        if (f.isDir() && !f.isSymLink() && !f.isJunction()) next << f.absoluteFilePath();
                    }
                    if (shown.elapsed() > 700) { deliver(false); shown.restart(); }
                }
                level = next;
            }
        } else if (path == "recent:") {
            out = recent();
        } else if (path == "trash:") {
            out = trashed();
        } else if (path == "starred:") {
            for (const QString &p : stars) if (const QFileInfo f(p); f.exists()) out << itemOf(f);
        } else {
            const QDir d(path);
            if (!d.exists()) error = "This folder is gone.";
            else if (!d.isReadable()) error = "You can't open this folder.";
            else for (const auto &e : QDirListing(path, QDirListing::IteratorFlag::IncludeHidden)) {
                if (stale()) return;
                const QFileInfo f = e.fileInfo();
                if (hidden || !isHidden(f)) out << itemOf(f);
            }
        }
        if (stale()) return;
        for (Item &i : out) if (i.dir && !stale()) i.items = contents(i.path);
        deliver(true);
    });
}

// ── Doing things ────────────────────────────────────────────────────────────
enum class Op { Copy, Move, Trash, Delete };
#ifdef Q_OS_WIN
static bool oldOperate(Op op, const QStringList &paths, const QString &dir, bool rename)
{
    QString from, to = QDir::toNativeSeparators(dir) + QChar(0);
    for (const QString &p : paths) from += QDir::toNativeSeparators(p) + QChar(0);
    from += QChar(0);
    SHFILEOPSTRUCTW o{};
    o.wFunc = op == Op::Copy ? FO_COPY : op == Op::Move ? FO_MOVE : FO_DELETE;
    o.pFrom = LPCWSTR(from.utf16());
    o.pTo = dir.isEmpty() ? nullptr : LPCWSTR(to.utf16());
    o.fFlags = FOF_NOCONFIRMMKDIR | (op == Op::Trash ? FOF_ALLOWUNDO | FOF_NOCONFIRMATION : op == Op::Delete ? FOF_NOCONFIRMATION : 0) | (rename ? FOF_RENAMEONCOLLISION : 0);
    return !SHFileOperationW(&o) && !o.fAnyOperationsAborted;
}
// Windows' own copying: its progress, its questions, its undo in Explorer.
static void operate(Op op, const QStringList &paths, const QString &dir, std::function<void(bool)> done)
{
    const HWND owner = GetForegroundWindow();
    auto *t = QThread::create([=] {
        OleInitialize(nullptr);
        IFileOperation *f = nullptr;
        bool ok = SUCCEEDED(CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&f)));
        if (ok) {
            DWORD flags = FOF_NOCONFIRMMKDIR | FOFX_ADDUNDORECORD;
            if (op == Op::Trash) flags = FOFX_RECYCLEONDELETE | FOF_NOCONFIRMATION | FOF_WANTNUKEWARNING | FOFX_ADDUNDORECORD;
            if (op == Op::Delete) flags = FOF_NOCONFIRMATION; // we have asked already
            const bool rename = op == Op::Copy && !paths.isEmpty() && QFileInfo(paths[0]).absolutePath() == dir;
            if (rename) flags |= FOF_RENAMEONCOLLISION;
            f->SetOperationFlags(flags);
            f->SetOwnerWindow(owner);
            IShellItem *to = nullptr;
            if (!dir.isEmpty()) SHCreateItemFromParsingName(LPCWSTR(QDir::toNativeSeparators(dir).utf16()), nullptr, IID_PPV_ARGS(&to));
            bool missing = false; // not every Windows-like system has this one
            for (const QString &p : paths) {
                IShellItem *i = nullptr;
                if (FAILED(SHCreateItemFromParsingName(LPCWSTR(QDir::toNativeSeparators(p).utf16()), nullptr, IID_PPV_ARGS(&i)))) continue;
                HRESULT h = S_OK;
                if (op == Op::Copy && to) h = f->CopyItem(i, to, nullptr, nullptr);
                else if (op == Op::Move && to) h = f->MoveItem(i, to, nullptr, nullptr);
                else if (op == Op::Trash || op == Op::Delete) h = f->DeleteItem(i, nullptr);
                missing |= h == E_NOTIMPL;
                i->Release();
            }
            ok = missing ? oldOperate(op, paths, dir, rename) : SUCCEEDED(f->PerformOperations());
            if (to) to->Release();
            f->Release();
        }
        OleUninitialize();
        QMetaObject::invokeMethod(qApp, [done, ok] { done(ok); });
    });
    QObject::connect(t, &QThread::finished, t, &QObject::deleteLater);
    t->start();
}
#else
static void operate(Op op, const QStringList &paths, const QString &dir, std::function<void(bool)> done)
{
    bool ok = true;
    for (const QString &p : paths) {
        const QString to = dir + "/" + QFileInfo(p).fileName();
        if (op == Op::Trash) ok = QFile::moveToTrash(p) && ok;
        else if (op == Op::Delete) ok = (QFileInfo(p).isDir() ? QDir(p).removeRecursively() : QFile::remove(p)) && ok;
        else if (op == Op::Move) ok = QFile::rename(p, to) && ok;
        else ok = QFile::copy(p, to) && ok;
    }
    done(ok);
}
#endif

FilesBackend::FilesBackend(const QStringList &folders)
{
    s_self = this;
    QFile f(config());
    if (f.open(QIODevice::ReadOnly)) m_settings = QJsonDocument::fromJson(f.readAll()).object().toVariantMap();
    m_starred = m_settings.value("starred").toStringList();
    for (const QString &p : folders) if (const QString r = resolve(p, QDir::homePath()); !r.isEmpty()) m_folders << r;
    if (m_folders.isEmpty()) m_folders << QDir::homePath();
    readColors();
    readPlaces();
    connect(&m_watch, &QFileSystemWatcher::fileChanged, this, [this] { QTimer::singleShot(120, this, &FilesBackend::readColors); });
    auto *drives = new QTimer(this); // a stick put in, or pulled out
    connect(drives, &QTimer::timeout, this, &FilesBackend::readPlaces);
    drives->start(4000);
    connect(QGuiApplication::clipboard(), &QClipboard::dataChanged, this, [this] {
        const QMimeData *m = QGuiApplication::clipboard()->mimeData();
        QStringList now;
        if (m) for (const QUrl &u : m->urls()) now << u.toLocalFile();
        if (now != m_cut) m_cut.clear();
        emit clipboardChanged();
    });
}
QString FilesBackend::home() const { return QDir::homePath(); }
void FilesBackend::readColors()
{
    const QString file = paths::configDir() + "/colors/Colors.json";
    if (!m_watch.files().contains(file)) m_watch.addPath(file); // it's replaced, not rewritten
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly)) return;
    const QVariantMap c = QJsonDocument::fromJson(f.readAll()).object().toVariantMap();
    if (c.isEmpty() || c == m_colors) return;
    m_colors = c;
    emit colorsChanged();
}
void FilesBackend::readPlaces()
{
    QVariantList l;
    const auto add = [&](const QString &name, const QString &path, const QString &icon, int group, bool eject = false) { l << QVariantMap{{"name", name}, {"path", path}, {"icon", icon}, {"group", group}, {"eject", eject}}; };
    add("Home", QDir::homePath(), "user-home", 0);
    add("Recent", "recent:", "document-open-recent", 0);
    add("Starred", "starred:", "starred", 0);
    add("Desktop", QStandardPaths::writableLocation(QStandardPaths::DesktopLocation), "user-desktop", 0);
    add("Network", "network:", "network-workgroup", 0);
    add("Trash", "trash:", "user-trash", 0);
#ifdef Q_OS_WIN
    for (const QFileInfo &d : QDir::drives()) {
        const QString root = d.absoluteFilePath();
        const UINT kind = GetDriveTypeW(LPCWSTR(root.utf16()));
        if (kind == DRIVE_NO_ROOT_DIR) continue;
        const QStorageInfo s(root);
        if (kind != DRIVE_FIXED && !s.isReady()) continue;
        const bool system = root.startsWith(qEnvironmentVariable("SystemDrive"), Qt::CaseInsensitive);
        QString name = s.name();
        if (name.isEmpty()) name = system ? "Windows" : kind == DRIVE_REMOVABLE ? "Removable drive" : "Drive";
        add(name + " (" + root.left(2) + ")", root, kind == DRIVE_REMOVABLE || kind == DRIVE_CDROM ? "drive-removable-media" : "drive-harddisk-solidstate", 1, kind == DRIVE_REMOVABLE);
    }
#else
    add("OS", "/", "drive-harddisk-solidstate", 1);
#endif
    if (l == m_places) return;
    m_places = l;
    emit placesChanged();
}
QVariant FilesBackend::setting(const QString &key, const QVariant &otherwise) const { return m_settings.value(key, otherwise); }
void FilesBackend::remember(const QString &key, const QVariant &value)
{
    if (m_settings.value(key) == value) return;
    m_settings[key] = value;
    QDir().mkpath(QFileInfo(config()).absolutePath());
    QSaveFile f(config());
    if (f.open(QIODevice::WriteOnly)) { f.write(QJsonDocument(QJsonObject::fromVariantMap(m_settings)).toJson()); f.commit(); }
}
QString FilesBackend::sizeText(double b) const
{
    if (b < 1000) return b == 1 ? "1 byte" : QString::number(qint64(b)) + " bytes";
    static const char *units[] = {"kB", "MB", "GB", "TB"};
    int u = -1;
    while (b >= 1000 && u < 3) { b /= 1000; ++u; }
    return QString::number(b, 'f', 1) + " " + units[u];
}
QString FilesBackend::dateText(double ms) const
{
    const QDateTime t = QDateTime::fromMSecsSinceEpoch(qint64(ms));
    const QDate today = QDate::currentDate();
    const QString clock = QLocale::system().timeFormat(QLocale::ShortFormat).contains("AP", Qt::CaseInsensitive) ? t.toString("h:mm AP") : t.toString("HH:mm");
    if (t.date() == today) return "Today, " + clock;
    if (t.date() == today.addDays(-1)) return "Yesterday, " + clock;
    return QLocale::c().toString(t.date(), "d MMM yyyy");
}
QString FilesBackend::titleOf(const QString &p) const
{
    for (const QVariant &v : m_places) if (v.toMap()["path"].toString().compare(p, Qt::CaseInsensitive) == 0) return v.toMap()["name"].toString();
    return QFileInfo(p).fileName().isEmpty() ? QDir::toNativeSeparators(p) : QFileInfo(p).fileName();
}
QVariantList FilesBackend::crumbs(const QString &p) const
{
    // From home or a drive down, as Nautilus has it.
    if (special(p)) return {QVariantMap{{"name", titleOf(p)}, {"path", p}, {"icon", p == "recent:" ? "document-open-recent" : p == "trash:" ? "user-trash" : "starred"}}};
    QVariantList l;
    QString at = QDir::cleanPath(p);
    const QString h = QDir::homePath();
    for (;;) {
        const bool isHome = at.compare(h, Qt::CaseInsensitive) == 0, root = QDir(at).isRoot();
        l.prepend(QVariantMap{{"name", isHome ? "Home" : titleOf(at)}, {"path", at}, {"icon", isHome ? "user-home" : root ? "drive-harddisk-solidstate" : ""}});
        if (isHome || root) break;
        const QString up = QFileInfo(at).absolutePath();
        if (up == at) break;
        at = up;
    }
    return l;
}
QString FilesBackend::resolve(const QString &typed, const QString &from) const
{
    QString p = typed.trimmed();
    if (special(p)) return p;
    if (p.startsWith("file:")) p = QUrl(p).toLocalFile();
#ifdef Q_OS_WIN
    static const QRegularExpression var("%([^%]+)%");
    for (auto m = var.match(p); m.hasMatch(); m = var.match(p)) p.replace(m.capturedStart(), m.capturedLength(), qEnvironmentVariable(m.captured(1).toUtf8().constData()));
    if (p.size() == 2 && p[1] == ':') p += '/';
#endif
    p = paths::toNative(QDir::fromNativeSeparators(p));
    if (p == "~" || p.startsWith("~/")) p = QDir::homePath() + p.mid(1);
    const QFileInfo f(QDir(from), p);
    return f.isDir() ? QDir::cleanPath(f.absoluteFilePath()) : f.isFile() ? f.absolutePath() : QString();
}

void FilesBackend::open(const QString &p)
{
#ifdef Q_OS_WIN
    if (p == "network:") { ShellExecuteW(nullptr, L"open", L"explorer.exe", L"shell:NetworkPlacesFolder", nullptr, SW_SHOWNORMAL); return; }
    const QString file = QDir::toNativeSeparators(p), dir = QDir::toNativeSeparators(QFileInfo(p).absolutePath());
    if (INT_PTR(ShellExecuteW(nullptr, nullptr, LPCWSTR(file.utf16()), nullptr, LPCWSTR(dir.utf16()), SW_SHOWNORMAL)) == SE_ERR_NOASSOC) openWith(p);
#else
    qInfo() << "open" << p;
#endif
}
void FilesBackend::openWith(const QString &p)
{
#ifdef Q_OS_WIN
    const QString file = QDir::toNativeSeparators(p);
    OPENASINFO i{LPCWSTR(file.utf16()), nullptr, OAIF_ALLOW_REGISTRATION | OAIF_EXEC};
    SHOpenWithDialog(GetForegroundWindow(), &i);
#else
    qInfo() << "open with" << p;
#endif
}
void FilesBackend::newWindow(const QString &p) { QProcess::startDetached(QCoreApplication::applicationFilePath(), {"--files", p}); }
void FilesBackend::terminal(const QString &p)
{
#ifdef Q_OS_WIN
    const QString dir = QDir::toNativeSeparators(p), args = "-w new new-tab --profile Astral -d \"" + (dir.endsWith('\\') ? dir + '\\' : dir) + "\"";
    if (INT_PTR(ShellExecuteW(nullptr, L"open", L"wt.exe", LPCWSTR(args.utf16()), nullptr, SW_SHOWNORMAL)) <= 32)
        ShellExecuteW(nullptr, L"open", L"powershell.exe", nullptr, LPCWSTR(dir.utf16()), SW_SHOWNORMAL);
#else
    qInfo() << "terminal" << p;
#endif
}

// Explorer's own format, so cutting here and pasting there works, and back.
static const char *EFFECT = "application/x-qt-windows-mime;value=\"Preferred DropEffect\"";
void FilesBackend::copy(const QStringList &paths, bool cut)
{
    auto *m = new QMimeData;
    QList<QUrl> urls;
    for (const QString &p : paths) urls << QUrl::fromLocalFile(p);
    m->setUrls(urls);
    const quint32 effect = cut ? 2 : 5; // DROPEFFECT_MOVE, or COPY and LINK
    m->setData(EFFECT, QByteArray(reinterpret_cast<const char *>(&effect), 4));
    m_cut = cut ? paths : QStringList();
    QGuiApplication::clipboard()->setMimeData(m);
    emit clipboardChanged();
}
void FilesBackend::copyText(const QString &t) { QGuiApplication::clipboard()->setText(t); }
bool FilesBackend::canPaste() const { const QMimeData *m = QGuiApplication::clipboard()->mimeData(); return m && m->hasUrls(); }
void FilesBackend::paste(const QString &dir)
{
    const QMimeData *m = QGuiApplication::clipboard()->mimeData();
    if (!m || !m->hasUrls()) return;
    const QByteArray e = m->data(EFFECT);
    const bool move = e.size() >= 4 && (e[0] & 2) && !(e[0] & 1);
    bring(m->urls(), dir, move);
    if (move) QGuiApplication::clipboard()->clear();
}
void FilesBackend::bring(const QList<QUrl> &urls, const QString &dir, bool move)
{
    QStringList l;
    for (const QUrl &u : urls) {
        const QString p = u.toLocalFile();
        if (!p.isEmpty() && p != dir && !(move && QFileInfo(p).absolutePath() == dir)) l << p;
    }
    if (l.isEmpty()) return;
    operate(move ? Op::Move : Op::Copy, l, dir, [this, dir](bool) { emit changed(dir); emit changed({}); });
}
void FilesBackend::send(const QStringList &paths, bool move)
{
#ifdef Q_OS_WIN
    IFileDialog *d = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&d)))) return;
    d->SetOptions(FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    d->SetTitle(move ? L"Move to" : L"Copy to");
    d->SetOkButtonLabel(move ? L"Move" : L"Copy");
    IShellItem *i = nullptr; PWSTR s = nullptr;
    if (SUCCEEDED(d->Show(GetForegroundWindow())) && SUCCEEDED(d->GetResult(&i)) && SUCCEEDED(i->GetDisplayName(SIGDN_FILESYSPATH, &s))) {
        const QString dir = QDir::fromNativeSeparators(QString::fromWCharArray(s));
        operate(move ? Op::Move : Op::Copy, paths, dir, [this](bool) { emit changed({}); });
        CoTaskMemFree(s);
    }
    if (i) i->Release();
    d->Release();
#else
    qInfo() << (move ? "move" : "copy") << paths;
#endif
}
void FilesBackend::trash(const QStringList &p) { operate(Op::Trash, p, {}, [this](bool) { emit changed({}); }); }
void FilesBackend::remove(const QStringList &p)
{
#ifdef Q_OS_WIN
    QStringList notes;
    for (const QString &f : p) if (f.contains("/$Recycle.Bin/", Qt::CaseInsensitive)) notes << noteOf(f);
#else
    const QStringList notes;
#endif
    operate(Op::Delete, p, {}, [this, notes](bool) { for (const QString &n : notes) QFile::remove(n); emit changed({}); });
}
void FilesBackend::restore(const QStringList &l)
{
#ifdef Q_OS_WIN
    const QList<Item> all = trashed();
    for (const QString &p : l)
        for (const Item &i : all)
            if (i.path == p) {
                if (QFileInfo::exists(i.origin)) { emit failed(QString("There already is a “%1” where it was.").arg(i.name)); continue; }
                QDir().mkpath(QFileInfo(i.origin).absolutePath());
                if (QFile::rename(p, i.origin)) QFile::remove(noteOf(p));
                else emit failed(QString("“%1” couldn't be restored.").arg(i.name));
            }
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
#else
    qInfo() << "restore" << l;
#endif
    emit changed({});
}
void FilesBackend::emptyTrash()
{
#ifdef Q_OS_WIN
    SHEmptyRecycleBinW(nullptr, nullptr, SHERB_NOCONFIRMATION | SHERB_NOPROGRESSUI | SHERB_NOSOUND);
#endif
    emit changed({});
}
static QString nameProblem(const QString &n)
{
    if (n.trimmed().isEmpty()) return "A name is needed.";
    static const QRegularExpression bad(R"([\\/:*?"<>|])");
    if (n.contains(bad)) return R"(Names can't have \ / : * ? " < > |)";
    if (n.endsWith('.') || n.endsWith(' ')) return "Names can't end with a dot or a space.";
    return {};
}
QString FilesBackend::rename(const QString &path, const QString &name)
{
    if (const QString p = nameProblem(name); !p.isEmpty()) return p;
    const QFileInfo f(path);
    const QString to = f.absolutePath() + "/" + name;
    if (to == path) return {};
    if (QFileInfo::exists(to) && to.compare(path, Qt::CaseInsensitive)) return "There already is one with this name.";
    if (!QFile::rename(path, to)) return "It couldn't be renamed. Is it open?";
    emit changed(f.absolutePath());
    return {};
}
QString FilesBackend::create(const QString &dir, const QString &name, bool folder)
{
    if (const QString p = nameProblem(name); !p.isEmpty()) return p;
    const QString to = dir + "/" + name;
    if (QFileInfo::exists(to)) return "There already is one with this name.";
    QFile f(to);
    if (folder ? !QDir().mkpath(to) : !f.open(QIODevice::WriteOnly | QIODevice::NewOnly)) return "It couldn't be made here.";
    emit changed(dir);
    return {};
}
static QString tar()
{
#ifdef Q_OS_WIN
    return qEnvironmentVariable("SystemRoot") + "/System32/tar.exe"; // bsdtar: it does zip, 7z, …
#else
    return "bsdtar";
#endif
}
void FilesBackend::compress(const QStringList &l, const QString &name)
{
    if (l.isEmpty()) return;
    const QString dir = QFileInfo(l[0]).absolutePath();
    if (QFileInfo::exists(dir + "/" + name)) { emit failed(QString("There already is a “%1”.").arg(name)); return; }
    QStringList args{"-a", "-cf", name, "--"};
    for (const QString &p : l) args << QFileInfo(p).fileName();
    auto *p = new QProcess(this);
    p->setWorkingDirectory(dir);
    connect(p, &QProcess::finished, this, [=, this](int code) { if (code) emit failed(QString("“%1” couldn't be made.").arg(name)); emit changed(dir); p->deleteLater(); });
    p->start(tar(), args);
}
void FilesBackend::extract(const QString &path)
{
    const QFileInfo f(path);
    QString to = f.absolutePath() + "/" + (f.completeBaseName().endsWith(".tar") ? f.completeBaseName().chopped(4) : f.completeBaseName());
    const QString base = to;
    for (int n = 2; QFileInfo::exists(to); ++n) to = base + " " + QString::number(n);
    QDir().mkpath(to);
    auto *p = new QProcess(this);
    connect(p, &QProcess::finished, this, [=, this](int code) { if (code) { QDir().rmdir(to); emit failed(QString("“%1” couldn't be extracted.").arg(f.fileName())); } emit changed(f.absolutePath()); p->deleteLater(); });
    p->start(tar(), {"-xf", path, "-C", to});
}
void FilesBackend::properties(const QString &p)
{
#ifdef Q_OS_WIN
    SHObjectProperties(GetForegroundWindow(), SHOP_FILEPATH, LPCWSTR(QDir::toNativeSeparators(p).utf16()), nullptr);
#else
    qInfo() << "properties" << p;
#endif
}
void FilesBackend::star(const QStringList &l, bool on)
{
    for (const QString &p : l) { m_starred.removeAll(p); if (on) m_starred << p; }
    remember("starred", m_starred);
    emit starredChanged();
}
void FilesBackend::eject(const QString &path)
{
#ifdef Q_OS_WIN
    // The drive's own "Eject", from Explorer's menu for it.
    IShellItem *i = nullptr; IContextMenu *m = nullptr;
    if (SUCCEEDED(SHCreateItemFromParsingName(LPCWSTR(QDir::toNativeSeparators(path).utf16()), nullptr, IID_PPV_ARGS(&i))) && SUCCEEDED(i->BindToHandler(nullptr, BHID_SFUIObject, IID_PPV_ARGS(&m)))) {
        const HMENU menu = CreatePopupMenu();
        m->QueryContextMenu(menu, 0, 1, 0x7fff, CMF_NORMAL);
        CMINVOKECOMMANDINFO c{};
        c.cbSize = sizeof c; c.lpVerb = "eject"; c.nShow = SW_SHOWNORMAL;
        if (FAILED(m->InvokeCommand(&c))) emit failed("The drive is in use.");
        DestroyMenu(menu);
    }
    if (m) m->Release();
    if (i) i->Release();
    QTimer::singleShot(1500, this, &FilesBackend::readPlaces);
#else
    qInfo() << "eject" << path;
#endif
}

// ── Pictures ────────────────────────────────────────────────────────────────
[[maybe_unused]] static bool blank(const QImage &img)
{
    const QImage small = img.scaled(16, 16, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < small.height(); ++y)
        for (int x = 0; x < small.width(); ++x)
            if (small.pixel(x, y) & 0xffffff) return false;
    return true;
}
static QImage drawSvg(const QString &file, QSize want)
{
    QImage img(want, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QSvgRenderer r(file);
    QPainter p(&img);
    if (r.isValid()) {
        QSizeF s = r.defaultSize();
        s.scale(want, Qt::KeepAspectRatio);
        r.render(&p, QRectF(QPointF((want.width() - s.width()) / 2, (want.height() - s.height()) / 2), s));
    }
    return img;
}
QImage FileIcons::requestImage(const QString &raw, QSize *size, const QSize &requested)
{
    const QString id = QUrl::fromPercentEncoding(raw.toUtf8());
    const int logical = id.section('/', 0, 0).toInt();
    const QString name = id.section('/', 1);
    const QSize want = requested.width() > 0 ? requested : QSize(logical, logical);
    QImage img;
    if (name.startsWith("own:")) img = platform::appIcon(QDir::toNativeSeparators(name.mid(4)), want.width());
    if (img.isNull() || blank(img)) {
        // The theme has two sets of folders: filled ones, and drawn ones for small sizes.
        QString file = icons::find(name.startsWith("own:") ? "application-x-executable" : name, logical <= 32 ? 16 : 48);
        if (file.isEmpty()) file = icons::find(name.startsWith("folder") ? "folder" : "text-x-generic", logical <= 32 ? 16 : 48);
        img = file.endsWith(".svg") ? drawSvg(file, want) : QImage(file).scaled(want, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    if (size) *size = img.size();
    return img;
}
QImage SymbolicIcons::requestImage(const QString &id, QSize *size, const QSize &requested)
{
    const QSize want = requested.width() > 0 ? requested : QSize(16, 16);
    QImage img = drawSvg(":/astral/qml/files/symbolic/" + id.section('/', 0, 0) + ".svg", want);
    QPainter p(&img);
    p.setCompositionMode(QPainter::CompositionMode_SourceIn);
    p.fillRect(img.rect(), QColor("#" + id.section('/', 1, 1)));
    if (size) *size = img.size();
    return img;
}
QImage Thumbnails::requestImage(const QString &raw, QSize *size, const QSize &requested)
{
    const QString path = QUrl::fromPercentEncoding(raw.toUtf8());
    const QSize box = requested.width() > 0 ? requested : QSize(256, 256);
    QImage img;
#ifdef Q_OS_WIN
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IShellItemImageFactory *f = nullptr;
    if (SUCCEEDED(SHCreateItemFromParsingName(LPCWSTR(QDir::toNativeSeparators(path).utf16()), nullptr, IID_PPV_ARGS(&f)))) {
        HBITMAP b = nullptr;
        if (SUCCEEDED(f->GetImage(SIZE{box.width(), box.height()}, SIIGBF_THUMBNAILONLY | SIIGBF_BIGGERSIZEOK, &b)) && b) { img = QImage::fromHBITMAP(b); DeleteObject(b); }
        f->Release();
    }
    if (blank(img)) img = {}; // a handler that gave up: the type's icon says more
    CoUninitialize();
#endif
    if (img.isNull()) {
        QImageReader r(path);
        r.setAutoTransform(true);
        QSize s = r.size();
        if (s.isValid() && (s.width() > box.width() || s.height() > box.height())) { s.scale(box, Qt::KeepAspectRatio); r.setScaledSize(s); }
        img = r.read();
    }
    if (img.width() > box.width() || img.height() > box.height()) img = img.scaled(box, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    if (size) *size = img.size();
    return img;
}

int files::run(QGuiApplication &app, const QStringList &args)
{
    app.setApplicationName("files");
    app.setApplicationDisplayName("Files");
    app.setQuitOnLastWindowClosed(true);
    FilesBackend backend(args);
    qmlRegisterType<FileModel>("Astral.Files", 1, 0, "FileModel");
    QQmlApplicationEngine engine;
    engine.addImageProvider("files", new FileIcons);
    engine.addImageProvider("symbolic", new SymbolicIcons);
    engine.addImageProvider("thumb", new Thumbnails);
    engine.rootContext()->setContextProperty("Backend", &backend);
    engine.load(QUrl("qrc:/astral/qml/files/Files.qml"));
    return engine.rootObjects().isEmpty() ? 3 : app.exec();
}
