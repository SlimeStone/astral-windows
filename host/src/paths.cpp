#include "paths.h"
#include "platform.h"
#include <QCoreApplication>
#include <QDir>
#include <QRegularExpression>

namespace paths {

QString home()
{
    static const QString h = [] {
        QString v = qEnvironmentVariable("ASTRAL_HOME");
        if (v.isEmpty())
            v = QDir::homePath();
        return QDir::fromNativeSeparators(v);
    }();
    return h;
}

QString toQml(const QString &native)
{
    const QString p = QDir::fromNativeSeparators(native);
    return p.size() > 1 && p[1] == u':' ? u'/' + p : p;
}

QString qmlHome() { return toQml(home()); }
QString configDir() { return home() + "/.config/quickshell"; }
QString cacheDir() { return home() + "/.cache"; }
QString dataDir() { return home() + "/.local/share"; }
QString appDir() { return QCoreApplication::applicationDirPath(); }

QString toNative(const QString &in)
{
    QString p = in;
    if (p.startsWith("file://"))
        p = p.mid(7);
#ifdef Q_OS_WIN
    p = QDir::fromNativeSeparators(p);
    if (p.size() > 2 && p[0] == u'/' && p[1].isLetter() && p[2] == u':')
        p = p.mid(1);
    else if (p == "/tmp" || p.startsWith("/tmp/"))
        p = QDir::fromNativeSeparators(QDir::tempPath()) + p.mid(4);
#endif
    if (p == "~" || p.startsWith("~/"))
        p = home() + p.mid(1);
    return p;
}

QString fixText(const QString &text)
{
#ifdef Q_OS_WIN
    // "/C:/x" → "C:/x", but not in "file:///C:/x" (and "file://" + "/C:/…").
    static const QRegularExpression drive(QStringLiteral("(?<![A-Za-z0-9/])/([A-Za-z]:/)"));
    static const QRegularExpression tmp(QStringLiteral("(?<![A-Za-z0-9_./-])/tmp(?=/|\\b)"));
    QString t = text;
    t.replace(drive, "\\1");
    t.replace(tmp, QDir::fromNativeSeparators(QDir::tempPath()));
    return t;
#else
    return text;
#endif
}

bool isVirtual(const QString &p)
{
#ifdef Q_OS_WIN
    return p.startsWith("/proc/") || p.startsWith("/sys/") || p == "/etc/hostname" || p == "/etc/os-release";
#else
    Q_UNUSED(p);
    return false;
#endif
}

bool readVirtual(const QString &p, QByteArray *out)
{
    if (!isVirtual(p))
        return false;
    return platform::virtualFile(p, out);
}

QString pipeName(const QString &what)
{
    QString user = qEnvironmentVariable("USERNAME", qEnvironmentVariable("USER", "user"));
    user.remove(QRegularExpression("[^A-Za-z0-9_-]"));
    return "astral-" + qEnvironmentVariable("ASTRAL_INSTANCE", user) + "-" + what;
}
}
