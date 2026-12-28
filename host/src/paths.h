#pragma once
// Unix path conventions the shell's QML relies on, mapped onto this machine.
//
// The QML builds URLs as "file://" + path and paths as $HOME + "/…". On
// Windows HOME is handed to QML as "/C:/Users/me": with "file://" in front
// that is a correct URL, and toNative() drops the leading slash wherever the
// string is really used as a path.
#include <QByteArray>
#include <QString>
#include <QStringList>

namespace paths {
QString home();          // native, forward slashes
QString qmlHome();       // as QML sees it
QString configDir();     // ~/.config/quickshell
QString cacheDir();      // ~/.cache
QString dataDir();       // ~/.local/share
QString appDir();        // where astral.exe lives
QString toQml(const QString &native);
QString toNative(const QString &path); // /C:/x, file:///C:/x, ~/x, /tmp/x
QString fixText(const QString &text);  // every /C:/ inside a command line
bool readVirtual(const QString &path, QByteArray *out); // /proc, /sys
bool isVirtual(const QString &path);
QString pipeName(const QString &what); // per-user local socket name
}
