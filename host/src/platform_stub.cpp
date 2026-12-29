// A stand-in for Windows, for working on the shell on Linux: no window
// management, made-up batteries and players.
#include "platform.h"
#include <QDir>
#include <QLockFile>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QGuiApplication>
#include <QProcess>
#include <QSettings>
#include <QTimer>
namespace platform {
Bus *Bus::get() { static Bus b; return &b; }
bool virtualFile(const QString &, QByteArray *) { return false; }
static QHash<QWindow *, int> s_layers;
static void restack()
{
    static QTimer *t = nullptr;
    if (!t) {
        t = new QTimer(qApp);
        t->setInterval(300);
        QObject::connect(t, &QTimer::timeout, [] {
            static QString last;
            QString now;
            for (int l = 0; l < 4; ++l)
                for (auto it = s_layers.begin(); it != s_layers.end(); ++it)
                    if (it.value() == l && it.key()->isVisible()) now += QString("%1 %2 %3,%4 %5x%6\n").arg(l).arg(it.key()->title()).arg(it.key()->x()).arg(it.key()->y()).arg(it.key()->width()).arg(it.key()->height());
            if (now == last) return;
            last = now;
            if (qEnvironmentVariableIsSet("ASTRAL_WM_TRACE")) qInfo().noquote() << "surfaces\n" + now;
            for (int l = 0; l < 4; ++l)
                for (auto it = s_layers.begin(); it != s_layers.end(); ++it)
                    if (it.value() == l && it.key()->isVisible()) it.key()->raise();
        });
        t->start();
    }
}
void setupSurface(QWindow *w, Layer l, bool, quint64) { s_layers[w] = l; restack(); }
void setSurfaceLayer(QWindow *w, Layer l) { s_layers[w] = l; }
void setInputRegion(QWindow *, const QRegion *) {}
void focusSurface(QWindow *w) { w->requestActivate(); }
void forgetSurface(QWindow *w) { s_layers.remove(w); }
void raiseLock(QWindow *w) { w->raise(); }
QImage grabScreen(const QRect &r) { QImage i(r.size(), QImage::Format_RGB32); i.fill(QColor("#402020")); return i; }
QImage grabWindow(quintptr) { return {}; }
void shareGraphics() {}
void useSharedGraphics(QQuickWindow *, bool) {}
void leaveSharedGraphics(QObject *) {}
void trimGraphics() {}
QImage appIcon(const QString &, int) { return {}; }
void engageLockGuard(bool) {}
bool verifyPassword(const QString &p, QString *) { return p == "test"; }
qint64 idleMs() { static QElapsedTimer t = [] { QElapsedTimer e; e.start(); return e; }(); return t.elapsed(); }
bool nameHeld(const QString &name) { QLockFile l(QDir::tempPath() + "/" + name + ".lock"); return !l.tryLock(0); }
bool onlyOne(const QString &name, int waitMs) { static QLockFile l(QDir::tempPath() + "/" + name + ".lock"); l.setStaleLockTime(0); return l.tryLock(waitMs); }
QList<QWindow *> stacking(QList<QWindow *> windows) { return windows; }
bool clipboardPrivate() { return false; }
QString userName() { return "commander"; }
double earlyScale(double w) { return w > 0 ? w : 1; }
bool freshLogin() { return qEnvironmentVariableIsSet("ASTRAL_FRESH"); }
void leaveSession(const QString &how) { qInfo() << "leave" << how; QCoreApplication::quit(); }
void startup() {}
void shutdownCleanup(bool) {}
int restoreEverything() { return 0; }
Battery battery() { Battery b; b.present = true; b.level = .78; b.state = 2; b.rate = 11.4; b.energy = 44; b.capacity = 57; b.design = 60; b.toEmpty = 14000; return b; }
static int s_profile = 1;
int powerProfile() { return s_profile; }
void setPowerProfile(int p) { s_profile = p; }
void setBrightness(int) {}
static QList<AudioNode> s_audio = {{"sink-a", "Speakers", "Speakers", true, true, false, .55}, {"sink-b", "Headphones", "Headphones", true, false, false, .3}, {"src-a", "Microphone", "Microphone", false, true, false, .8}};
QList<AudioNode> audioNodes() { return s_audio; }
void setNodeVolume(const QString &id, double v) { for (auto &a : s_audio) if (a.id == id) a.volume = v; }
void setNodeMuted(const QString &id, bool m) { for (auto &a : s_audio) if (a.id == id) a.muted = m; }
void setDefaultNode(const QString &id) { bool sink = false; for (auto &a : s_audio) if (a.id == id) sink = a.sink; for (auto &a : s_audio) if (a.sink == sink) a.isDefault = a.id == id; emit Bus::get()->audioChanged(); }
QList<MediaSession> mediaSessions() { MediaSession m; m.app = "Spotify.exe"; m.name = "Spotify"; m.title = "Starlight"; m.artist = "Test"; m.album = "Album"; m.state = 1; m.length = 200; m.position = 30; m.next = m.previous = m.play = m.pause = m.seek = true; return {m}; }
void mediaCommand(const QString &a, const QString &w, double v) { qInfo() << "media" << a << w << v; }
BtState bluetooth() { BtState s; s.present = s.enabled = true; s.name = "astral"; s.devices = {{"1", "Buds", "AA:BB:CC:DD:EE:FF", "audio-headphones", true, true, .6}}; return s; }
void bluetoothCommand(const QString &w, const QString &id) { qInfo() << "bluetooth" << w << id; }
bool radioOn(const QString &, bool *p) { if (p) *p = true; return true; }
void setRadio(const QString &, bool) {}
QList<TrayIcon> trayIcons() { return {}; }
void trayClick(quint64, Qt::MouseButton) {}
QList<AppInfo> installedApps()
{
    QList<AppInfo> l;
    for (const QFileInfo &f : QDir("/usr/share/applications").entryInfoList({"*.desktop"}, QDir::Files)) {
        QSettings s(f.filePath(), QSettings::IniFormat);
        s.beginGroup("Desktop Entry");
        if (s.value("NoDisplay").toBool()) continue;
        l << AppInfo{f.completeBaseName(), s.value("Name").toString(), s.value("Icon").toString(), "", "", s.value("StartupWMClass").toString(), s.value("Comment").toString(), ""};
    }
    return l;
}
void launchApp(const QString &id) { qInfo() << "launch" << id; }
}
