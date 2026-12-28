#pragma once
// Files: the Linux desktop's file manager (Nautilus in its Astral dress) for
// Windows, where Explorer can't be dressed. files.exe [folder…]
#include <QAbstractListModel>
#include <QFileSystemWatcher>
#include <QGuiApplication>
#include <QQuickImageProvider>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QVariant>
#include <atomic>
#include <memory>

namespace files {
struct Item {
    QString name, path, icon, origin; // origin: where something in the trash came from
    bool dir = false, hidden = false, picture = false;
    qint64 size = 0, modified = 0;
    int items = -1;
};
int run(QGuiApplication &app, const QStringList &args);
}

class FileModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(QString path READ path WRITE setPath NOTIFY pathChanged) // a folder, or recent: starred: trash:
    Q_PROPERTY(QString query READ query WRITE setQuery NOTIFY pathChanged)
    Q_PROPERTY(QString sort READ sort WRITE setSort NOTIFY orderChanged) // name size modified
    Q_PROPERTY(bool descending READ descending WRITE setDescending NOTIFY orderChanged)
    Q_PROPERTY(bool hidden READ hidden WRITE setHidden NOTIFY orderChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    Q_PROPERTY(QString error READ error NOTIFY loadingChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
public:
    enum Role { Name = Qt::UserRole + 1, Path, IsDir, Icon, Picture, Size, Modified, Starred, Origin };
    explicit FileModel(QObject *parent = nullptr);
    ~FileModel() override { ++*m_run; }
    int rowCount(const QModelIndex &p = {}) const override { return p.isValid() ? 0 : int(m_items.size()); }
    QVariant data(const QModelIndex &i, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    QString path() const { return m_path; }
    void setPath(const QString &p);
    QString query() const { return m_query; }
    void setQuery(const QString &q);
    QString sort() const { return m_sort; }
    void setSort(const QString &s) { if (s != m_sort) { m_sort = s; emit orderChanged(); arrange(); } }
    bool descending() const { return m_descending; }
    void setDescending(bool d) { if (d != m_descending) { m_descending = d; emit orderChanged(); arrange(); } }
    bool hidden() const { return m_hidden; }
    void setHidden(bool h) { if (h != m_hidden) { m_hidden = h; emit orderChanged(); refresh(); } }
    bool loading() const { return m_loading; }
    QString error() const { return m_error; }
    int count() const { return int(m_items.size()); }
    Q_INVOKABLE QVariantMap get(int row) const;
    Q_INVOKABLE int indexOf(const QString &path) const;
    Q_INVOKABLE void refresh();
signals:
    void pathChanged();
    void orderChanged();
    void loadingChanged();
    void countChanged();
    void listed(); // the rows are new
private:
    void arrange();
    void put(QList<files::Item> items);
    QList<files::Item> m_items;
    QString m_path, m_query, m_sort = "name", m_error;
    bool m_descending = false, m_hidden = false, m_loading = false;
    std::shared_ptr<std::atomic<int>> m_run = std::make_shared<std::atomic<int>>(0); // a newer listing makes older ones stop
    QFileSystemWatcher m_watch;
    QTimer m_soon;
};

class FilesBackend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap colors READ colors NOTIFY colorsChanged)
    Q_PROPERTY(QVariantList places READ places NOTIFY placesChanged)
    Q_PROPERTY(QStringList cut READ cut NOTIFY clipboardChanged)
    Q_PROPERTY(bool canPaste READ canPaste NOTIFY clipboardChanged)
    Q_PROPERTY(QStringList starred READ starred NOTIFY starredChanged)
    Q_PROPERTY(QStringList folders READ folders CONSTANT) // to open at the start
    Q_PROPERTY(QString home READ home CONSTANT)
public:
    explicit FilesBackend(const QStringList &folders);
    static FilesBackend *get() { return s_self; }
    QVariantMap colors() const { return m_colors; }
    QVariantList places() const { return m_places; }
    QStringList cut() const { return m_cut; }
    bool canPaste() const;
    QStringList starred() const { return m_starred; }
    QStringList folders() const { return m_folders; }
    QString home() const;
    Q_INVOKABLE void open(const QString &path);
    Q_INVOKABLE void openWith(const QString &path);
    Q_INVOKABLE void newWindow(const QString &path);
    Q_INVOKABLE void terminal(const QString &path);
    Q_INVOKABLE void copy(const QStringList &paths, bool cut);
    Q_INVOKABLE void copyText(const QString &text);
    Q_INVOKABLE void paste(const QString &dir);
    Q_INVOKABLE void bring(const QList<QUrl> &urls, const QString &dir, bool move);
    Q_INVOKABLE void send(const QStringList &paths, bool move); // asks where to
    Q_INVOKABLE void trash(const QStringList &paths);
    Q_INVOKABLE void remove(const QStringList &paths);
    Q_INVOKABLE void restore(const QStringList &paths);
    Q_INVOKABLE void emptyTrash();
    Q_INVOKABLE QString rename(const QString &path, const QString &name); // the problem, or ""
    Q_INVOKABLE QString create(const QString &dir, const QString &name, bool folder);
    Q_INVOKABLE void compress(const QStringList &paths, const QString &name);
    Q_INVOKABLE void extract(const QString &path);
    Q_INVOKABLE void properties(const QString &path);
    Q_INVOKABLE void star(const QStringList &paths, bool on);
    Q_INVOKABLE void eject(const QString &path);
    Q_INVOKABLE QString sizeText(double bytes) const;
    Q_INVOKABLE QString dateText(double ms) const;
    Q_INVOKABLE QString titleOf(const QString &path) const;
    Q_INVOKABLE QVariantList crumbs(const QString &path) const;
    Q_INVOKABLE QString resolve(const QString &typed, const QString &from) const; // a folder, or ""
    Q_INVOKABLE QUrl url(const QString &path) const { return QUrl::fromLocalFile(path); }
    Q_INVOKABLE QVariant setting(const QString &key, const QVariant &otherwise) const;
    Q_INVOKABLE void remember(const QString &key, const QVariant &value);
signals:
    void colorsChanged();
    void placesChanged();
    void clipboardChanged();
    void starredChanged();
    void changed(const QString &dir); // one of our own operations is done
    void failed(const QString &what);
private:
    void readColors();
    void readPlaces();
    static FilesBackend *s_self;
    QVariantMap m_colors, m_settings;
    QVariantList m_places;
    QStringList m_cut, m_starred, m_folders;
    QFileSystemWatcher m_watch;
};

// image://files/<size>/<icon name>, image://symbolic/<name>/<rrggbb>, image://thumb/<path>
class FileIcons : public QQuickImageProvider {
public:
    FileIcons() : QQuickImageProvider(QQuickImageProvider::Image) {}
    QImage requestImage(const QString &id, QSize *size, const QSize &requested) override;
};
class SymbolicIcons : public QQuickImageProvider {
public:
    SymbolicIcons() : QQuickImageProvider(QQuickImageProvider::Image) {}
    QImage requestImage(const QString &id, QSize *size, const QSize &requested) override;
};
class Thumbnails : public QQuickImageProvider {
public:
    Thumbnails() : QQuickImageProvider(QQuickImageProvider::Image, QQmlImageProviderBase::ForceAsynchronousImageLoading) {}
    QImage requestImage(const QString &id, QSize *size, const QSize &requested) override;
};
