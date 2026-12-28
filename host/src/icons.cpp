#include "icons.h"
#include "paths.h"
#include "platform.h"
#include <QDirIterator>
#include <QFileInfo>
#include <QHash>
#include <QImageReader>
#include <QMutex>
#include <QPainter>
#include <QSvgRenderer>
#include <QUrl>

namespace icons {

QStringList themeRoots()
{
    const QString base = paths::dataDir() + "/icons/";
    return {base + "Astral-Icons", base + "candy-icons", base + "Adwaita", base + "breeze-dark", base + "hicolor"};
}

// name → files, theme by theme; built once.
static const QList<QHash<QString, QStringList>> &index()
{
    static const QList<QHash<QString, QStringList>> idx = [] {
        QList<QHash<QString, QStringList>> l;
        for (const QString &root : themeRoots()) {
            QHash<QString, QStringList> h;
            QDirIterator it(root, {"*.svg", "*.png"}, QDir::Files, QDirIterator::Subdirectories | QDirIterator::FollowSymlinks);
            while (it.hasNext()) {
                it.next();
                h[it.fileInfo().completeBaseName()] << it.filePath();
            }
            // Aliases: Windows can't rely on symlinks, so the theme's are in a list.
            QFile links(root + "/links.tsv");
            if (links.open(QIODevice::ReadOnly))
                for (const QByteArray &line : links.readAll().split('\n')) {
                    const auto f = line.trimmed().split('\t');
                    if (f.size() == 2 && !h.contains(QString::fromUtf8(f[0])))
                        h[QString::fromUtf8(f[0])] << root + "/" + QString::fromUtf8(f[1]);
                }
            l << h;
        }
        return l;
    }();
    return idx;
}

static int dirSize(const QString &path)
{
    // …/places/48/folder.svg, …/16x16/apps/x.png, …/scalable/apps/x.svg
    for (const QString &part : path.split('/')) {
        bool ok = false;
        const int n = part.section('x', 0, 0).section('@', 0, 0).toInt(&ok);
        if (ok && n > 0)
            return n;
    }
    return 96;
}

QString find(const QString &name, int size)
{
    if (name.isEmpty())
        return {};
    static QMutex lock;
    static QHash<QString, QString> cache;
    const QString key = name + "@" + QString::number(size);
    QMutexLocker l(&lock);
    if (cache.contains(key))
        return cache.value(key);
    QString found;
    for (const auto &theme : index()) {
        const QStringList files = theme.value(name);
        int best = 1 << 30;
        for (const QString &f : files) {
            const int d = qAbs(dirSize(f.section('/', -4)) - size);
            if (d < best) { best = d; found = f; }
        }
        if (!found.isEmpty())
            break;
    }
    cache.insert(key, found);
    return found;
}
}

static QImage render(const QString &file, const QSize &want)
{
    if (file.endsWith(".svg", Qt::CaseInsensitive)) {
        QSvgRenderer r(file);
        if (!r.isValid())
            return {};
        QSizeF s = r.defaultSize();
        s.scale(want, Qt::KeepAspectRatio);
        QImage img(want, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        QPainter p(&img);
        r.render(&p, QRectF(QPointF((want.width() - s.width()) / 2, (want.height() - s.height()) / 2), s));
        return img;
    }
    QImage img(file);
    return img.isNull() ? img : img.scaled(want, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

QImage IconProvider::requestImage(const QString &id, QSize *size, const QSize &requested)
{
    QString name = QUrl::fromPercentEncoding(id.toUtf8());
    if (const int q = name.indexOf('?'); q >= 0)
        name.truncate(q);
    QSize want = requested;
    if (want.width() <= 0) want.setWidth(want.height() > 0 ? want.height() : 96);
    if (want.height() <= 0) want.setHeight(want.width());
    QImage img;
    if (name.startsWith("app:")) {
        img = platform::appIcon(name.mid(4), want.width());
    } else {
        const QString file = QFileInfo(paths::toNative(name)).isAbsolute() ? paths::toNative(name) : icons::find(name, want.width());
        if (!file.isEmpty())
            img = render(file, want);
    }
    if (img.isNull()) {
        const QString file = icons::find("application-x-executable", want.width());
        if (!file.isEmpty())
            img = render(file, want);
    }
    if (img.isNull()) {
        img = QImage(want, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
    }
    if (size)
        *size = img.size();
    return img;
}
