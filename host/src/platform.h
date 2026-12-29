#pragma once
// What the QML modules need from the operating system.
#include <QByteArray>
#include <QImage>
#include <QList>
#include <QObject>
#include <QRect>
#include <QRegion>
#include <QString>
#include <QVariant>
#include <QVariantMap>
#include <QWindow>

class QQuickWindow;
#ifdef Q_OS_WIN
struct HWND__;
#endif
namespace platform {
bool virtualFile(const QString &path, QByteArray *out);

// Shell surfaces
enum Layer { Background, Bottom, Top, Overlay };
void setupSurface(QWindow *w, Layer layer, bool focusable, quint64 order = 0); // its place in the layer, higher is further up; 0: as it was
void setSurfaceLayer(QWindow *w, Layer layer);
void setInputRegion(QWindow *w, const QRegion *region); // device independent; null = all of it
void focusSurface(QWindow *w);
void forgetSurface(QWindow *w);
void raiseLock(QWindow *w);

// One graphics device for all the shell's windows, before the first is made.
void shareGraphics();
void useSharedGraphics(QQuickWindow *w, bool panel = false);
void leaveSharedGraphics(QObject *w); // it was drawn with, but no longer is
void trimGraphics(); // gives freed graphics memory back to Windows

// Pictures
QImage grabScreen(const QRect &nativeRect);
QImage grabWindow(quintptr hwnd);
QImage appIcon(const QString &parsingName, int size);

// Session
void engageLockGuard(bool on);          // keys, task manager and the watchdog
bool verifyPassword(const QString &password, QString *error);
qint64 idleMs();
QString userName();
bool clipboardPrivate();
QList<QWindow *> stacking(QList<QWindow *> windows); // bottom first
bool onlyOne(const QString &name, int waitMs); // false: another process has the name
bool nameHeld(const QString &name);      // a running process has it
double earlyScale(double wanted);        // before Qt starts; 0 = work it out
int watchdog(unsigned pid);
int restoreEverything();                 // after a shell that was killed
bool freshLogin();                       // the first start since signing in
void leaveSession(const QString &how);   // shutdown reboot logoff suspend hibernate lock
void startup();                          // once, in the shell instance
void shutdownCleanup(bool signingOut = false);

struct Battery { bool present = false; double level = 1; int state = 0; double rate = 0, energy = 0, capacity = 0, design = 0; qint64 toEmpty = 0, toFull = 0; };
Battery battery();
void setBrightness(int percent);
int powerProfile();
void setPowerProfile(int p);

// Sound
struct AudioNode { QString id, name, description; bool sink = true, isDefault = false, muted = false; double volume = 0; };
QList<AudioNode> audioNodes();
void setNodeVolume(const QString &id, double v);
void setNodeMuted(const QString &id, bool m);
void setDefaultNode(const QString &id);

// Media sessions
struct MediaSession {
    QString app, name, title, artist, album, albumArtist, art;
    int state = 0;                       // 0 stopped, 1 playing, 2 paused
    double position = 0, length = 0, rate = 1;
    bool next = false, previous = false, play = false, pause = false, seek = false, shuffleOk = false, loopOk = false, shuffle = false;
    int loop = 0;
};
QList<MediaSession> mediaSessions();
void mediaCommand(const QString &app, const QString &what, double arg = 0);

// Bluetooth
struct BtDevice { QString id, name, address, icon; bool connected = false, paired = false; double battery = -1; };
struct BtState { bool present = false, enabled = false, discovering = false; QString name; QList<BtDevice> devices; };
BtState bluetooth();
void bluetoothCommand(const QString &what, const QString &id = {}); // enable disable discover stop pair cancel forget connect disconnect
bool radioOn(const QString &kind, bool *present = nullptr);          // "wifi" "bluetooth"
void setRadio(const QString &kind, bool on);

// Tray
struct TrayIcon { quint64 key = 0; QString id, title, tip; QImage icon; };
QList<TrayIcon> trayIcons();
void trayClick(quint64 key, Qt::MouseButton b);

// Apps in the start menu
struct AppInfo { QString id, name, icon, target, args, cls, comment, folder; };
QList<AppInfo> installedApps();
void launchApp(const QString &id);

#ifdef Q_OS_WIN
// Pieces of startup, each in its own file.
void makeMessageWindow();
void watchSession(HWND__ *h);
void startGuard();                       // brings Windows back if the shell dies
void markClean();                        // …and this exit is meant
void startAudio();
void startWinRt();
void startTray();
void stopTray();
void yieldTop(bool fullscreen);
// Windows' look and interface, put away while the shell runs (look_win.cpp).
void takeWindows();
void giveWindowsBack(bool look);         // look = false: keep the colours, the shell comes back at the next sign-in
bool windowsUiHidden();
bool startsWithWindows();
#endif

class Bus : public QObject {
    Q_OBJECT
public:
    static Bus *get();
signals:
    void sessionLocked();
    void sessionUnlocked();
    void powerChanged();
    void audioChanged();
    void mediaChanged();
    void bluetoothChanged();
    void bluetoothDone(const QString &id, const QString &op, bool ok, const QString &error);
    void trayChanged();
    void appsChanged();
    void toast(const QVariantMap &m);  // a notification another program showed
};
}
