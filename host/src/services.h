#pragma once
// Quickshell.Services.*, Quickshell.Bluetooth and the idle monitor.
#include "core.h"
#include "platform.h"
#include <QElapsedTimer>

#define ENUM_SINGLETON(Name, Reg, ...) \
    class Name : public QObject { Q_OBJECT public: using QObject::QObject; enum Enum { __VA_ARGS__ }; Q_ENUM(Enum) \
        Q_INVOKABLE static QString toString(int e) { return QString::fromLatin1(QMetaEnum::fromType<Enum>().valueToKey(e)); } }

// ── PipeWire ────────────────────────────────────────────────────────────────
class PwNodeAudio : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool muted READ muted WRITE setMuted NOTIFY mutedChanged)
    Q_PROPERTY(float volume READ volume WRITE setVolume NOTIFY volumeChanged)
    Q_PROPERTY(QList<qreal> volumes READ volumes NOTIFY volumeChanged)
public:
    using QObject::QObject;
    QString id; bool m = false; double v = 0;
    bool muted() const { return m; }
    float volume() const { return v; }
    QList<qreal> volumes() const { return {v, v}; }
    void setMuted(bool on);
    void setVolume(float to);
signals:
    void mutedChanged(); void volumeChanged();
};
class PwNode : public QObject {
    Q_OBJECT
    Q_PROPERTY(uint id MEMBER id CONSTANT)
    Q_PROPERTY(QString name MEMBER name CONSTANT)
    Q_PROPERTY(QString description READ description NOTIFY propertiesChanged)
    Q_PROPERTY(QString nickname READ description NOTIFY propertiesChanged)
    Q_PROPERTY(bool isSink MEMBER sink CONSTANT)
    Q_PROPERTY(bool isStream READ no CONSTANT)
    Q_PROPERTY(bool ready READ yes CONSTANT)
    Q_PROPERTY(QVariantMap properties READ properties NOTIFY propertiesChanged)
    Q_PROPERTY(PwNodeAudio *audio READ audio CONSTANT)
public:
    explicit PwNode(QObject *p) : QObject(p) {}
    uint id = 0; QString name, desc; bool sink = true; PwNodeAudio m_audio;
    QString description() const { return desc; }
    bool yes() const { return true; } bool no() const { return false; }
    QVariantMap properties() const { return {{"node.name", name}, {"node.description", desc}, {"media.class", sink ? "Audio/Sink" : "Audio/Source"}}; }
    PwNodeAudio *audio() { return &m_audio; }
signals:
    void propertiesChanged();
};
class Pipewire : public QObject {
    Q_OBJECT
    Q_PROPERTY(ObjectModel *nodes READ nodes CONSTANT)
    Q_PROPERTY(ObjectModel *links READ links CONSTANT)
    Q_PROPERTY(ObjectModel *linkGroups READ links CONSTANT)
    Q_PROPERTY(PwNode *defaultAudioSink READ sink NOTIFY defaultAudioSinkChanged)
    Q_PROPERTY(PwNode *defaultAudioSource READ source NOTIFY defaultAudioSourceChanged)
    Q_PROPERTY(PwNode *preferredDefaultAudioSink READ sink WRITE prefer NOTIFY defaultAudioSinkChanged)
    Q_PROPERTY(PwNode *preferredDefaultAudioSource READ source WRITE prefer NOTIFY defaultAudioSourceChanged)
    Q_PROPERTY(bool ready READ yes CONSTANT)
public:
    explicit Pipewire(QObject *p = nullptr);
    ObjectModel *nodes() { return &m_nodes; } ObjectModel *links() { return &m_links; }
    PwNode *sink() const { return m_sink; } PwNode *source() const { return m_source; }
    void prefer(PwNode *n) { if (n) platform::setDefaultNode(n->name); }
    bool yes() const { return true; }
signals:
    void defaultAudioSinkChanged(); void defaultAudioSourceChanged();
private:
    void update();
    ObjectModel m_nodes, m_links;
    QPointer<PwNode> m_sink, m_source;
    uint m_next = 30;
};
class PwObjectTracker : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList objects MEMBER m_objects NOTIFY objectsChanged)
public:
    using QObject::QObject;
signals:
    void objectsChanged();
private:
    QVariantList m_objects;
};

// ── MPRIS ───────────────────────────────────────────────────────────────────
ENUM_SINGLETON(MprisPlaybackState, , Stopped, Playing, Paused);
ENUM_SINGLETON(MprisLoopState, , None, Track, Playlist);
class MprisPlayer : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool canControl READ yes CONSTANT)
    Q_PROPERTY(bool canPlay READ canPlay NOTIFY changed)
    Q_PROPERTY(bool canPause READ canPause NOTIFY changed)
    Q_PROPERTY(bool canTogglePlaying READ canToggle NOTIFY changed)
    Q_PROPERTY(bool canSeek READ canSeek NOTIFY changed)
    Q_PROPERTY(bool canGoNext READ canNext NOTIFY changed)
    Q_PROPERTY(bool canGoPrevious READ canPrevious NOTIFY changed)
    Q_PROPERTY(bool canQuit READ no CONSTANT)
    Q_PROPERTY(bool canRaise READ yes CONSTANT)
    Q_PROPERTY(QString identity READ identity CONSTANT)
    Q_PROPERTY(QString desktopEntry READ desktopEntry CONSTANT)
    Q_PROPERTY(QString dbusName READ dbusName CONSTANT)
    Q_PROPERTY(double position READ position WRITE setPosition NOTIFY positionChanged)
    Q_PROPERTY(bool positionSupported READ yes CONSTANT)
    Q_PROPERTY(double length READ length NOTIFY lengthChanged)
    Q_PROPERTY(bool lengthSupported READ hasLength NOTIFY lengthChanged)
    Q_PROPERTY(double volume READ one CONSTANT)
    Q_PROPERTY(bool volumeSupported READ no CONSTANT)
    Q_PROPERTY(QVariantMap metadata READ metadata NOTIFY metadataChanged)
    Q_PROPERTY(uint uniqueId MEMBER m_track NOTIFY trackChanged)
    Q_PROPERTY(QString trackTitle READ title NOTIFY metadataChanged)
    Q_PROPERTY(QString trackArtist READ artist NOTIFY metadataChanged)
    Q_PROPERTY(QString trackArtists READ artist NOTIFY metadataChanged)
    Q_PROPERTY(QString trackAlbum READ album NOTIFY metadataChanged)
    Q_PROPERTY(QString trackAlbumArtist READ albumArtist NOTIFY metadataChanged)
    Q_PROPERTY(QString trackArtUrl READ art NOTIFY metadataChanged)
    Q_PROPERTY(int playbackState READ state NOTIFY playbackStateChanged)
    Q_PROPERTY(bool isPlaying READ playing WRITE setPlaying NOTIFY playbackStateChanged)
    Q_PROPERTY(int loopState READ loop WRITE setLoop NOTIFY changed)
    Q_PROPERTY(bool loopSupported READ loopOk NOTIFY changed)
    Q_PROPERTY(bool shuffle READ shuffle WRITE setShuffle NOTIFY changed)
    Q_PROPERTY(bool shuffleSupported READ shuffleOk NOTIFY changed)
    Q_PROPERTY(double rate READ rate NOTIFY changed)
public:
    using QObject::QObject;
    platform::MediaSession s;
    void apply(const platform::MediaSession &n);
    bool yes() const { return true; } bool no() const { return false; } double one() const { return 1; }
    bool canPlay() const { return s.play; } bool canPause() const { return s.pause; } bool canToggle() const { return s.play || s.pause; }
    bool canSeek() const { return s.seek; } bool canNext() const { return s.next; } bool canPrevious() const { return s.previous; }
    QString identity() const { return s.name; }
    QString desktopEntry() const; QString dbusName() const { return "org.mpris.MediaPlayer2." + desktopEntry(); }
    double position() const; void setPosition(double p);
    double length() const { return s.length; } bool hasLength() const { return s.length > 0; }
    QVariantMap metadata() const;
    QString title() const { return s.title; } QString artist() const { return s.artist; } QString album() const { return s.album; }
    QString albumArtist() const { return s.albumArtist; } QString art() const { return s.art; }
    int state() const { return s.state; } bool playing() const { return s.state == 1; }
    void setPlaying(bool p) { platform::mediaCommand(s.app, p ? "play" : "pause"); }
    int loop() const { return s.loop; } void setLoop(int l) { platform::mediaCommand(s.app, "loop", l); }
    bool loopOk() const { return s.loopOk; }
    bool shuffle() const { return s.shuffle; } void setShuffle(bool on) { platform::mediaCommand(s.app, "shuffle", on); }
    bool shuffleOk() const { return s.shuffleOk; } double rate() const { return s.rate; }
    Q_INVOKABLE void next() { platform::mediaCommand(s.app, "next"); }
    Q_INVOKABLE void previous() { platform::mediaCommand(s.app, "previous"); }
    Q_INVOKABLE void play() { platform::mediaCommand(s.app, "play"); }
    Q_INVOKABLE void pause() { platform::mediaCommand(s.app, "pause"); }
    Q_INVOKABLE void stop() { platform::mediaCommand(s.app, "stop"); }
    Q_INVOKABLE void togglePlaying() { platform::mediaCommand(s.app, "toggle"); }
    Q_INVOKABLE void raise() { platform::mediaCommand(s.app, "raise"); }
    Q_INVOKABLE void quit() {}
    Q_INVOKABLE void seek(double by) { setPosition(position() + by); }
signals:
    void changed(); void positionChanged(); void lengthChanged(); void metadataChanged(); void trackChanged(); void postTrackChanged(); void playbackStateChanged();
private:
    QElapsedTimer m_since; uint m_track = 0;
};
class Mpris : public QObject {
    Q_OBJECT
    Q_PROPERTY(ObjectModel *players READ players CONSTANT)
public:
    explicit Mpris(QObject *p = nullptr);
    ObjectModel *players() { return &m_players; }
private:
    void update();
    ObjectModel m_players;
};

// ── UPower ──────────────────────────────────────────────────────────────────
ENUM_SINGLETON(UPowerDeviceState, , Unknown, Charging, Discharging, Empty, FullyCharged, PendingCharge, PendingDischarge);
ENUM_SINGLETON(UPowerDeviceType, , Unknown, LinePower, Battery);
ENUM_SINGLETON(PowerProfile, , PowerSaver, Balanced, Performance);
class UPowerDevice : public QObject {
    Q_OBJECT
    Q_PROPERTY(int type READ type NOTIFY changed)
    Q_PROPERTY(bool powerSupply READ yes CONSTANT)
    Q_PROPERTY(double energy READ energy NOTIFY changed)
    Q_PROPERTY(double energyCapacity READ capacity NOTIFY changed)
    Q_PROPERTY(double changeRate READ rate NOTIFY changed)
    Q_PROPERTY(double timeToEmpty READ toEmpty NOTIFY changed)
    Q_PROPERTY(double timeToFull READ toFull NOTIFY changed)
    Q_PROPERTY(double percentage READ level NOTIFY changed)
    Q_PROPERTY(bool isPresent READ present NOTIFY changed)
    Q_PROPERTY(int state READ state NOTIFY changed)
    Q_PROPERTY(double healthPercentage READ health NOTIFY changed)
    Q_PROPERTY(bool healthSupported READ hasHealth NOTIFY changed)
    Q_PROPERTY(bool isLaptopBattery READ present NOTIFY changed)
    Q_PROPERTY(QString nativePath READ native CONSTANT)
    Q_PROPERTY(QString model READ native CONSTANT)
    Q_PROPERTY(bool ready READ yes CONSTANT)
public:
    using QObject::QObject;
    platform::Battery b;
    bool yes() const { return true; } int type() const { return b.present ? 2 : 1; }
    double energy() const { return b.energy; } double capacity() const { return b.capacity; } double rate() const { return b.rate; }
    double toEmpty() const { return b.toEmpty; } double toFull() const { return b.toFull; } double level() const { return b.level; }
    bool present() const { return b.present; } int state() const { return b.state; }
    double health() const { return b.design > 0 ? qMin(100.0, b.capacity / b.design * 100) : 0; } bool hasHealth() const { return b.design > 0; }
    QString native() const { return "BAT0"; }
signals:
    void changed();
};
class UPower : public QObject {
    Q_OBJECT
    Q_PROPERTY(UPowerDevice *displayDevice READ device CONSTANT)
    Q_PROPERTY(ObjectModel *devices READ devices CONSTANT)
    Q_PROPERTY(bool onBattery READ onBattery NOTIFY onBatteryChanged)
public:
    explicit UPower(QObject *p = nullptr);
    UPowerDevice *device() { return &m_device; } ObjectModel *devices() { return &m_devices; }
    bool onBattery() const { return m_device.b.state == 2; }
signals:
    void onBatteryChanged();
private:
    void update();
    UPowerDevice m_device; ObjectModel m_devices; QTimer m_timer;
};
class PowerProfiles : public QObject {
    Q_OBJECT
    Q_PROPERTY(int profile READ profile WRITE setProfile NOTIFY profileChanged)
    Q_PROPERTY(bool hasPerformanceProfile READ yes CONSTANT)
    Q_PROPERTY(int degradationReason READ zero CONSTANT)
public:
    explicit PowerProfiles(QObject *p = nullptr);
    int profile() const { return m_profile; }
    void setProfile(int p) { platform::setPowerProfile(p); m_profile = p; emit profileChanged(); }
    bool yes() const { return true; } int zero() const { return 0; }
signals:
    void profileChanged();
private:
    int m_profile = 1; QTimer m_timer;
};

// ── The tray ────────────────────────────────────────────────────────────────
ENUM_SINGLETON(SystemTrayStatus, , Passive, Active, NeedsAttention);
class SystemTrayItem : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString id READ id CONSTANT)
    Q_PROPERTY(QString title READ title NOTIFY changed)
    Q_PROPERTY(int status READ one CONSTANT)
    Q_PROPERTY(int category READ one CONSTANT)
    Q_PROPERTY(QString icon READ icon NOTIFY changed)
    Q_PROPERTY(QString tooltipTitle READ tip NOTIFY changed)
    Q_PROPERTY(QString tooltipDescription READ none CONSTANT)
    Q_PROPERTY(bool hasMenu READ yes CONSTANT)
    Q_PROPERTY(QObject *menu READ menu CONSTANT)
    Q_PROPERTY(bool onlyMenu READ no CONSTANT)
public:
    using QObject::QObject;
    platform::TrayIcon i; int rev = 0;
    QString id() const { return i.id; } QString title() const { return i.title; } QString tip() const { return i.tip; } QString none() const { return {}; }
    QString icon() const { return QString("image://tray/%1/%2").arg(i.key).arg(rev); }
    int one() const { return 1; } bool yes() const { return true; } bool no() const { return false; }
    QObject *menu() { return &m_menu; }
    Q_INVOKABLE void activate() { platform::trayClick(i.key, Qt::LeftButton); }
    Q_INVOKABLE void secondaryActivate() { platform::trayClick(i.key, Qt::MiddleButton); }
    Q_INVOKABLE void scroll(int, bool) {}
    Q_INVOKABLE void display(QObject *, int, int) { platform::trayClick(i.key, Qt::RightButton); }
signals:
    void changed();
private:
    QsMenuEntry m_menu;
};
class SystemTray : public QObject {
    Q_OBJECT
    Q_PROPERTY(ObjectModel *items READ items CONSTANT)
public:
    explicit SystemTray(QObject *p = nullptr);
    ObjectModel *items() { return &m_items; }
private:
    void update();
    ObjectModel m_items;
};
class TrayImageProvider : public QQuickImageProvider {
public:
    TrayImageProvider() : QQuickImageProvider(QQuickImageProvider::Image) {}
    QImage requestImage(const QString &id, QSize *size, const QSize &want) override;
};

// ── Notifications ───────────────────────────────────────────────────────────
ENUM_SINGLETON(NotificationUrgency, , Low, Normal, Critical);
class NotificationCloseReason : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    enum Enum { Expired = 1, Dismissed, CloseRequested }; Q_ENUM(Enum)
};
class Notification;
class NotificationAction : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString identifier MEMBER identifier CONSTANT)
    Q_PROPERTY(QString text MEMBER text CONSTANT)
public:
    using QObject::QObject;
    QString identifier, text; Notification *owner = nullptr;
    Q_INVOKABLE void invoke();
};
class Retainable : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool retained READ no CONSTANT)
public:
    explicit Retainable(QObject *o) : QObject(o) {}
    bool no() const { return m_locks > 0; }
    static Retainable *qmlAttachedProperties(QObject *o);
    Q_INVOKABLE void lock() { ++m_locks; }
    Q_INVOKABLE void unlock() { if (--m_locks == 0 && m_dropped) release(); }
    Q_INVOKABLE void forceUnlock() { m_locks = 0; if (m_dropped) release(); }
    void drop() { m_dropped = true; emit dropped(); if (!m_locks) release(); }
signals:
    void dropped(); void aboutToDestroy();
private:
    void release() { emit aboutToDestroy(); parent()->deleteLater(); }
    int m_locks = 0; bool m_dropped = false;
};
QML_DECLARE_TYPEINFO(Retainable, QML_HAS_ATTACHED_PROPERTIES)
class Notification : public QObject {
    Q_OBJECT
    Q_PROPERTY(uint id MEMBER id CONSTANT)
    Q_PROPERTY(bool tracked READ tracked WRITE setTracked NOTIFY trackedChanged)
    Q_PROPERTY(bool lastGeneration READ no CONSTANT)
    Q_PROPERTY(double expireTimeout MEMBER expire_ NOTIFY changed)
    Q_PROPERTY(QString appName MEMBER appName NOTIFY changed)
    Q_PROPERTY(QString appIcon MEMBER appIcon NOTIFY changed)
    Q_PROPERTY(QString summary MEMBER summary NOTIFY changed)
    Q_PROPERTY(QString body MEMBER body NOTIFY changed)
    Q_PROPERTY(int urgency MEMBER urgency NOTIFY changed)
    Q_PROPERTY(QList<NotificationAction *> actions READ actionList NOTIFY changed)
    Q_PROPERTY(bool hasActionIcons READ no CONSTANT)
    Q_PROPERTY(bool resident READ no CONSTANT)
    Q_PROPERTY(bool transient READ no CONSTANT)
    Q_PROPERTY(QString desktopEntry MEMBER desktopEntry NOTIFY changed)
    Q_PROPERTY(QString image MEMBER image NOTIFY changed)
    Q_PROPERTY(bool hasInlineReply MEMBER reply NOTIFY changed)
    Q_PROPERTY(QString inlineReplyPlaceholder MEMBER replyHint NOTIFY changed)
    Q_PROPERTY(QVariantMap hints MEMBER hints NOTIFY changed)
public:
    using QObject::QObject;
    uint id = 0; double expire_ = 0; QString appName, appIcon, summary, body, desktopEntry, image; int urgency = 1; QVariantMap hints;
    QList<NotificationAction *> actions; bool m_tracked = false, m_closed = false, reply = false; QString replyHint;
    void fill(const QVariantMap &m);
    bool tracked() const { return m_tracked; }
    void setTracked(bool t);
    QList<NotificationAction *> actionList() const { return actions; }
    bool no() const { return false; } QString none() const { return {}; }
    void close(int reason);
    Q_INVOKABLE void expire() { close(1); }
    Q_INVOKABLE void dismiss() { close(2); }
    Q_INVOKABLE void sendInlineReply(const QString &) {}
signals:
    void closed(int reason); void trackedChanged(); void changed(); void invoked(const QString &action);
};
class NotificationServer : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool keepOnReload MEMBER b0) Q_PROPERTY(bool persistenceSupported MEMBER b1) Q_PROPERTY(bool bodySupported MEMBER b2)
    Q_PROPERTY(bool bodyMarkupSupported MEMBER b3) Q_PROPERTY(bool bodyHyperlinksSupported MEMBER b4) Q_PROPERTY(bool bodyImagesSupported MEMBER b5)
    Q_PROPERTY(bool actionsSupported MEMBER b6) Q_PROPERTY(bool actionIconsSupported MEMBER b7) Q_PROPERTY(bool imageSupported MEMBER b8)
    Q_PROPERTY(bool inlineReplySupported MEMBER b9) Q_PROPERTY(QStringList extraHints MEMBER m_hints)
    Q_PROPERTY(ObjectModel *trackedNotifications READ tracked CONSTANT)
public:
    explicit NotificationServer(QObject *p = nullptr);
    ~NotificationServer() override;
    ObjectModel *tracked() { return &m_tracked; }
    Notification *post(const QVariantMap &m);
    static NotificationServer *active();
signals:
    void notification(Notification *notification);
private:
    bool b0 = false, b1 = false, b2 = true, b3 = false, b4 = false, b5 = false, b6 = false, b7 = false, b8 = false, b9 = false;
    QStringList m_hints; ObjectModel m_tracked; uint m_next = 1;
    friend class Notification;
};

// ── PAM ─────────────────────────────────────────────────────────────────────
class PamResult : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    enum Enum { Success, Failed, Error, MaxTries }; Q_ENUM(Enum)
    Q_INVOKABLE static QString toString(int e) { return QString::fromLatin1(QMetaEnum::fromType<Enum>().valueToKey(e)); }
};
class PamError : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    enum Enum { StartFailed, TryAuthFailed, InternalError }; Q_ENUM(Enum)
    Q_INVOKABLE static QString toString(int e) { return QString::fromLatin1(QMetaEnum::fromType<Enum>().valueToKey(e)); }
};
class PamContext : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)
    Q_PROPERTY(QString config MEMBER m_config NOTIFY configChanged)
    Q_PROPERTY(QString configDirectory MEMBER m_dir NOTIFY configDirectoryChanged)
    Q_PROPERTY(QString user MEMBER m_user NOTIFY userChanged)
    Q_PROPERTY(QString message MEMBER m_message NOTIFY messageChanged)
    Q_PROPERTY(bool messageIsError MEMBER m_isError NOTIFY messageIsErrorChanged)
    Q_PROPERTY(bool responseRequired MEMBER m_required NOTIFY responseRequiredChanged)
    Q_PROPERTY(bool responseVisible READ no CONSTANT)
public:
    using QObject::QObject;
    bool active() const { return m_active; } bool no() const { return false; }
    void setActive(bool a) { if (a) start(); else abort(); }
    Q_INVOKABLE bool start();
    Q_INVOKABLE void abort();
    Q_INVOKABLE void respond(const QString &r);
signals:
    void completed(int result); void error(int error); void pamMessage();
    void activeChanged(); void configChanged(); void configDirectoryChanged(); void userChanged(); void messageChanged(); void messageIsErrorChanged(); void responseRequiredChanged();
private:
    void say(const QString &m, bool err, bool needs);
    bool m_hooked = false, m_active = false, m_isError = false, m_required = false;
    QString m_config, m_dir, m_user, m_message;
    int m_round = 0;
};

// ── Bluetooth ───────────────────────────────────────────────────────────────
ENUM_SINGLETON(BluetoothAdapterState, , Disabled, Enabled, Enabling, Disabling, Blocked);
ENUM_SINGLETON(BluetoothDeviceState, , Disconnected, Connected, Disconnecting, Connecting);
class BluetoothAdapter;
class BluetoothDevice : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString address READ address CONSTANT)
    Q_PROPERTY(QString name READ name NOTIFY changed)
    Q_PROPERTY(QString deviceName READ name NOTIFY changed)
    Q_PROPERTY(QString icon READ icon NOTIFY changed)
    Q_PROPERTY(int state READ state NOTIFY stateChanged)
    Q_PROPERTY(bool connected READ connected WRITE setConnected NOTIFY connectedChanged)
    Q_PROPERTY(bool paired READ paired NOTIFY pairedChanged)
    Q_PROPERTY(bool bonded READ paired NOTIFY pairedChanged)
    Q_PROPERTY(bool pairing MEMBER pairing NOTIFY pairingChanged)
    Q_PROPERTY(bool trusted READ paired WRITE ignore NOTIFY pairedChanged)
    Q_PROPERTY(bool blocked READ no CONSTANT)
    Q_PROPERTY(bool batteryAvailable READ hasBattery NOTIFY changed)
    Q_PROPERTY(double battery READ battery NOTIFY changed)
    Q_PROPERTY(BluetoothAdapter *adapter READ adapter CONSTANT)
    Q_PROPERTY(QString dbusPath READ path CONSTANT)
public:
    BluetoothDevice(BluetoothAdapter *a, QObject *p) : QObject(p), m_adapter(a) {}
    platform::BtDevice d; bool pairing = false; int moving = 0; // 2 disconnecting, 3 connecting
    QString address() const { return d.address; } QString name() const { return d.name; } QString icon() const { return d.icon; }
    int state() const { return moving ? moving : d.connected ? 1 : 0; }
    bool connected() const { return d.connected; } void setConnected(bool c) { c ? connect() : disconnect(); }
    bool paired() const { return d.paired; } void ignore(bool) {} bool no() const { return false; }
    bool hasBattery() const { return d.battery >= 0; } double battery() const { return d.battery; }
    BluetoothAdapter *adapter() const { return m_adapter; }
    QString path() const { return "/org/bluez/hci0/dev_" + QString(d.address).replace(':', '_'); }
    Q_INVOKABLE void connect(); Q_INVOKABLE void disconnect(); Q_INVOKABLE void pair(); Q_INVOKABLE void cancelPair(); Q_INVOKABLE void forget();
signals:
    void changed(); void stateChanged(); void connectedChanged(); void pairedChanged(); void pairingChanged();
private:
    BluetoothAdapter *m_adapter;
};
class BluetoothAdapter : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString name READ name NOTIFY nameChanged)
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged)
    Q_PROPERTY(int state READ state NOTIFY enabledChanged)
    Q_PROPERTY(bool discoverable READ no CONSTANT)
    Q_PROPERTY(bool discovering READ discovering WRITE setDiscovering NOTIFY discoveringChanged)
    Q_PROPERTY(bool pairable READ enabled NOTIFY enabledChanged)
    Q_PROPERTY(ObjectModel *devices READ devices CONSTANT)
    Q_PROPERTY(QString adapterId READ hci CONSTANT)
    Q_PROPERTY(QString dbusPath READ hciPath CONSTANT)
public:
    using QObject::QObject;
    platform::BtState s; ObjectModel m_devices;
    QString name() const { return s.name; } bool enabled() const { return s.enabled; } int state() const { return s.enabled ? 1 : 0; }
    void setEnabled(bool e) { platform::bluetoothCommand(e ? "enable" : "disable"); }
    bool discovering() const { return s.discovering; } void setDiscovering(bool d) { platform::bluetoothCommand(d ? "discover" : "stop"); }
    bool no() const { return false; } ObjectModel *devices() { return &m_devices; }
    QString hci() const { return "hci0"; } QString hciPath() const { return "/org/bluez/hci0"; }
    void apply(const platform::BtState &n);
    void done(const QString &id, const QString &op, bool ok, const QString &error);
signals:
    void nameChanged(); void enabledChanged(); void discoveringChanged();
};
class Bluetooth : public QObject {
    Q_OBJECT
    Q_PROPERTY(BluetoothAdapter *defaultAdapter READ adapter NOTIFY defaultAdapterChanged)
    Q_PROPERTY(ObjectModel *adapters READ adapters CONSTANT)
    Q_PROPERTY(ObjectModel *devices READ devices CONSTANT)
public:
    explicit Bluetooth(QObject *p = nullptr);
    BluetoothAdapter *adapter() { return m_present ? &m_adapter : nullptr; }
    ObjectModel *adapters() { return &m_adapters; } ObjectModel *devices() { return &m_adapter.m_devices; }
signals:
    void defaultAdapterChanged();
private:
    void update();
    BluetoothAdapter m_adapter; ObjectModel m_adapters; bool m_present = false;
};

// ── Idle ────────────────────────────────────────────────────────────────────
class IdleMonitor : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool enabled MEMBER m_enabled NOTIFY enabledChanged)
    Q_PROPERTY(double timeout MEMBER m_timeout NOTIFY timeoutChanged)
    Q_PROPERTY(bool respectInhibitors MEMBER m_respect NOTIFY respectInhibitorsChanged)
    Q_PROPERTY(bool isIdle READ isIdle NOTIFY isIdleChanged)
public:
    explicit IdleMonitor(QObject *p = nullptr);
    bool isIdle() const { return m_idle; }
signals:
    void enabledChanged(); void timeoutChanged(); void respectInhibitorsChanged(); void isIdleChanged();
private:
    void tick();
    bool m_enabled = true, m_respect = true, m_idle = false; double m_timeout = 0; QTimer m_timer;
};
void registerServices();
