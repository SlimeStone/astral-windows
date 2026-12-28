#include "services.h"
#include "icons.h"
#include "paths.h"
#include <QFileInfo>
#include <QRegularExpression>
#include <QTextDocumentFragment>
#include <QThreadPool>
#include <QUrl>
#include <functional>

using platform::Bus;

// Brings a model's objects in line with a list from the system: `match` says
// which object is which entry, `make` builds a new one, `apply` updates.
template<class T, class S>
static void syncModel(ObjectModel &model, const QList<S> &list, std::function<bool(T *, const S &)> match, std::function<T *(const S &)> make, std::function<void(T *, const S &)> apply)
{
    QList<QObject *> next, gone = model.values();
    for (const S &s : list) {
        T *found = nullptr;
        for (QObject *o : model.values())
            if (match(static_cast<T *>(o), s)) { found = static_cast<T *>(o); break; }
        if (found) { gone.removeAll(found); apply(found, s); }
        else found = make(s);
        next << found;
    }
    model.setAll(next);
    for (QObject *o : gone)
        o->deleteLater();
}

// ── PipeWire ────────────────────────────────────────────────────────────────
void PwNodeAudio::setMuted(bool on)
{
    if (on == m) return;
    m = on;
    platform::setNodeMuted(id, on);
    emit mutedChanged();
}
void PwNodeAudio::setVolume(float to)
{
    to = qBound(0.f, to, 1.f);
    if (qAbs(to - v) < 0.0005) return;
    v = to;
    platform::setNodeVolume(id, to);
    emit volumeChanged();
}
Pipewire::Pipewire(QObject *p) : QObject(p)
{
    connect(Bus::get(), &Bus::audioChanged, this, &Pipewire::update);
    update();
}
void Pipewire::update()
{
    const auto list = platform::audioNodes();
    auto apply = [](PwNode *n, const platform::AudioNode &a) {
        if (n->desc != a.description) { n->desc = a.description; emit n->propertiesChanged(); }
        if (qAbs(n->m_audio.v - a.volume) > 0.004) { n->m_audio.v = a.volume; emit n->m_audio.volumeChanged(); }
        if (n->m_audio.m != a.muted) { n->m_audio.m = a.muted; emit n->m_audio.mutedChanged(); }
    };
    syncModel<PwNode, platform::AudioNode>(m_nodes, list,
        [](PwNode *n, const platform::AudioNode &a) { return n->name == a.id; },
        [&](const platform::AudioNode &a) {
            auto *n = new PwNode(this);
            n->id = m_next++; n->name = a.id; n->sink = a.sink; n->m_audio.id = a.id;
            apply(n, a);
            return n;
        }, apply);
    PwNode *sink = nullptr, *source = nullptr;
    for (const auto &a : list)
        if (a.isDefault)
            for (QObject *o : m_nodes.values())
                if (auto *n = static_cast<PwNode *>(o); n->name == a.id)
                    (a.sink ? sink : source) = n;
    if (sink != m_sink) { m_sink = sink; emit defaultAudioSinkChanged(); }
    if (source != m_source) { m_source = source; emit defaultAudioSourceChanged(); }
}

// ── MPRIS ───────────────────────────────────────────────────────────────────
QString MprisPlayer::desktopEntry() const
{
    static const QList<QPair<QString, QString>> known = {
        {"spotify", "spotify"}, {"brave", "brave"}, {"msedge", "microsoft-edge"}, {"chrome", "google-chrome"}, {"firefox", "firefox"}, {"308046b0af4a39cb", "firefox"},
        {"zen", "zen"}, {"vlc", "vlc"}, {"mpv", "mpv"}, {"zunemusic", "media-player"}, {"applemusic", "apple-music"}, {"tidal", "tidal"}, {"foobar", "foobar2000"},
    };
    for (const auto &[k, v] : known)
        if (s.app.contains(k, Qt::CaseInsensitive))
            return v;
    QString a = s.app.section('!', 0, 0).section('_', 0, 0).section('.', -1).toLower();
    if (a == "exe") a = s.app.section('.', 0, 0).toLower();
    return a.isEmpty() ? "player" : a;
}
void MprisPlayer::apply(const platform::MediaSession &n)
{
    const platform::MediaSession o = s;
    s = n;
    m_since.restart();
    const bool track = o.title != n.title || o.artist != n.artist || o.album != n.album;
    if (track) { ++m_track; emit trackChanged(); }
    if (track || o.art != n.art || o.albumArtist != n.albumArtist) emit metadataChanged();
    if (track) emit postTrackChanged();
    if (o.state != n.state) emit playbackStateChanged();
    if (!qFuzzyCompare(o.length + 1, n.length + 1)) emit lengthChanged();
    if (qAbs(o.position - n.position) > 1.5) emit positionChanged();
    emit changed();
}
double MprisPlayer::position() const
{
    double p = s.position;
    if (s.state == 1 && m_since.isValid())
        p += m_since.elapsed() / 1000.0 * s.rate;
    return s.length > 0 ? qMin(p, s.length) : p;
}
void MprisPlayer::setPosition(double p)
{
    s.position = qBound(0.0, p, s.length > 0 ? s.length : p);
    m_since.restart();
    platform::mediaCommand(s.app, "seek", s.position);
    emit positionChanged();
}
QVariantMap MprisPlayer::metadata() const
{
    return {{"xesam:title", s.title}, {"xesam:artist", QStringList{s.artist}}, {"xesam:album", s.album}, {"mpris:artUrl", s.art},
            {"mpris:length", qlonglong(s.length * 1e6)},
            // There's no track id on Windows; one that changes with the track will do.
            {"mpris:trackid", QString("/astral/track/%1").arg(qHash(s.title + '\n' + s.artist + '\n' + s.album), 0, 16)}};
}
Mpris::Mpris(QObject *p) : QObject(p)
{
    connect(Bus::get(), &Bus::mediaChanged, this, &Mpris::update);
    update();
}
void Mpris::update()
{
    syncModel<MprisPlayer, platform::MediaSession>(m_players, platform::mediaSessions(),
        [](MprisPlayer *m, const platform::MediaSession &s) { return m->s.app == s.app; },
        [this](const platform::MediaSession &s) { auto *m = new MprisPlayer(this); m->apply(s); return m; },
        [](MprisPlayer *m, const platform::MediaSession &s) { m->apply(s); });
}

// ── UPower ──────────────────────────────────────────────────────────────────
UPower::UPower(QObject *p) : QObject(p)
{
    m_devices.insert(&m_device);
    connect(&m_timer, &QTimer::timeout, this, &UPower::update);
    connect(Bus::get(), &Bus::powerChanged, this, &UPower::update);
    m_timer.start(10000);
    update();
}
void UPower::update()
{
    const bool was = onBattery();
    m_device.b = platform::battery();
    emit m_device.changed();
    if (was != onBattery()) emit onBatteryChanged();
}
PowerProfiles::PowerProfiles(QObject *p) : QObject(p), m_profile(platform::powerProfile())
{
    connect(&m_timer, &QTimer::timeout, this, [this] {
        const int now = platform::powerProfile();
        if (now != m_profile) { m_profile = now; emit profileChanged(); }
    });
    m_timer.start(5000);
}

// ── The tray ────────────────────────────────────────────────────────────────
SystemTray::SystemTray(QObject *p) : QObject(p)
{
    connect(Bus::get(), &Bus::trayChanged, this, &SystemTray::update);
    update();
}
void SystemTray::update()
{
    syncModel<SystemTrayItem, platform::TrayIcon>(m_items, platform::trayIcons(),
        [](SystemTrayItem *i, const platform::TrayIcon &t) { return i->i.key == t.key; },
        [this](const platform::TrayIcon &t) { auto *i = new SystemTrayItem(this); i->i = t; return i; },
        [](SystemTrayItem *i, const platform::TrayIcon &t) {
            if (i->i.icon.cacheKey() == t.icon.cacheKey() && i->i.tip == t.tip && i->i.title == t.title) return;
            if (i->i.icon.cacheKey() != t.icon.cacheKey()) ++i->rev;
            i->i = t;
            emit i->changed();
        });
}
QImage TrayImageProvider::requestImage(const QString &id, QSize *size, const QSize &want)
{
    const quint64 key = id.section('/', 0, 0).toULongLong();
    QImage img;
    for (const auto &t : platform::trayIcons())
        if (t.key == key) img = t.icon;
    if (img.isNull()) return img;
    if (size) *size = img.size();
    return want.width() > 0 && want.height() > 0 ? img.scaled(want, Qt::KeepAspectRatio, Qt::SmoothTransformation) : img;
}

// ── Notifications ───────────────────────────────────────────────────────────
static NotificationServer *s_server = nullptr;
NotificationServer *NotificationServer::active() { return s_server; }
NotificationServer::NotificationServer(QObject *p) : QObject(p)
{
    s_server = this;
    connect(Bus::get(), &Bus::toast, this, [this](const QVariantMap &m) { post(m); });
}
NotificationServer::~NotificationServer() { if (s_server == this) s_server = nullptr; }

void Notification::fill(const QVariantMap &m)
{
    appName = m.value("app").toString(); appIcon = m.value("icon").toString();
    summary = m.value("summary").toString(); body = m.value("body").toString();
    urgency = m.value("urgency", 1).toInt(); expire_ = m.value("expire", 0).toDouble();
    hints = m.value("hints").toMap();
    desktopEntry = hints.value("desktop-entry").toString();
    image = m.value("image", hints.value("image-path")).toString();
    if (image.startsWith("file://") || image.startsWith("image://")) {}
    else if (QFileInfo(paths::toNative(image)).isAbsolute()) image = "file://" + paths::toQml(paths::toNative(image));
    else if (!image.isEmpty()) image = "image://icon/" + image;
    qDeleteAll(actions); actions.clear(); reply = false;
    for (const QVariant &v : m.value("actions").toList()) {
        if (v.toMap().value("id") == "inline-reply") { reply = true; replyHint = v.toMap().value("text").toString(); continue; }
        auto *a = new NotificationAction(this);
        a->identifier = v.toMap().value("id").toString(); a->text = v.toMap().value("text").toString(); a->owner = this;
        actions << a;
    }
    emit changed();
}
void NotificationAction::invoke() { emit owner->invoked(identifier); owner->dismiss(); }
Retainable *Retainable::qmlAttachedProperties(QObject *o)
{
    if (auto *r = o->findChild<Retainable *>({}, Qt::FindDirectChildrenOnly)) return r;
    return new Retainable(o);
}
void Notification::setTracked(bool t)
{
    if (t == m_tracked) return;
    if (!t) { close(2); return; }
    m_tracked = true;
    if (s_server) s_server->m_tracked.insert(this);
    emit trackedChanged();
}
void Notification::close(int reason)
{
    if (m_closed) return;
    m_closed = true;
    m_tracked = false;
    emit closed(reason);
    if (s_server) s_server->m_tracked.remove(this);
    Retainable::qmlAttachedProperties(this)->drop();
}
Notification *NotificationServer::post(const QVariantMap &m)
{
    const uint replaces = m.value("replaces").toUInt();
    for (QObject *o : m_tracked.values())
        if (auto *n = static_cast<Notification *>(o); replaces && n->id == replaces) { n->fill(m); return n; }
    auto *n = new Notification(this);
    QQmlEngine::setObjectOwnership(n, QQmlEngine::CppOwnership);
    n->id = replaces ? replaces : m_next++;
    m_next = qMax(m_next, n->id + 1);
    n->fill(m);
    emit notification(n);
    if (!n->m_tracked) { n->close(2); return nullptr; }
    return n;
}

// ── PAM ─────────────────────────────────────────────────────────────────────
void PamContext::say(const QString &m, bool err, bool needs)
{
    m_message = m; m_isError = err; m_required = needs;
    emit messageChanged(); emit messageIsErrorChanged(); emit responseRequiredChanged(); emit pamMessage();
}
bool PamContext::start()
{
    if (m_active) return false;
    m_active = true; ++m_round;
    emit activeChanged();
    const int round = m_round;
    // Unlocked through Windows' own screen (a PIN, a fingerprint): that counts.
    if (!m_hooked) connect(Bus::get(), &Bus::sessionUnlocked, this, [this] {
        if (!m_active) return;
        m_active = false; ++m_round; m_required = false;
        emit activeChanged(); emit completed(PamResult::Success);
    });
    m_hooked = true;
    QMetaObject::invokeMethod(this, [this, round] { if (m_active && round == m_round) say("Password: ", false, true); }, Qt::QueuedConnection);
    return true;
}
void PamContext::abort()
{
    if (!m_active) return;
    m_active = false; ++m_round;
    m_required = false;
    emit responseRequiredChanged(); emit activeChanged();
}
void PamContext::respond(const QString &r)
{
    if (!m_active || !m_required) return;
    m_required = false; emit responseRequiredChanged();
    const int round = m_round;
    QPointer<PamContext> self(this);
    QThreadPool::globalInstance()->start([self, r, round] {
        QString why;
        const bool ok = platform::verifyPassword(r, &why);
        QMetaObject::invokeMethod(qGuiApp, [self, ok, why, round] {
            if (!self || self->m_round != round || !self->m_active) return;
            if (!why.isEmpty()) self->say(why, !ok, false);
            self->m_active = false; emit self->activeChanged();
            emit self->completed(ok ? PamResult::Success : PamResult::Failed);
        });
    });
}

// ── Bluetooth ───────────────────────────────────────────────────────────────
void BluetoothDevice::connect() { moving = 3; emit stateChanged(); platform::bluetoothCommand("connect", d.id); }
void BluetoothDevice::disconnect() { moving = 2; emit stateChanged(); platform::bluetoothCommand("disconnect", d.id); }
void BluetoothDevice::pair() { pairing = true; emit pairingChanged(); platform::bluetoothCommand("pair", d.id); }
void BluetoothDevice::cancelPair() { platform::bluetoothCommand("cancel", d.id); if (pairing) { pairing = false; emit pairingChanged(); } }
void BluetoothDevice::forget() { platform::bluetoothCommand("forget", d.id); }
void BluetoothAdapter::apply(const platform::BtState &n)
{
    const platform::BtState o = s;
    s = n;
    if (o.name != n.name) emit nameChanged();
    if (o.enabled != n.enabled) emit enabledChanged();
    if (o.discovering != n.discovering) emit discoveringChanged();
    syncModel<BluetoothDevice, platform::BtDevice>(m_devices, n.devices,
        [](BluetoothDevice *b, const platform::BtDevice &d) { return b->d.address == d.address; },
        [this](const platform::BtDevice &d) { auto *b = new BluetoothDevice(this, this); b->d = d; return b; },
        [](BluetoothDevice *b, const platform::BtDevice &d) {
            const platform::BtDevice o = b->d;
            b->d = d;
            if (o.paired != d.paired) emit b->pairedChanged();
            if (o.connected != d.connected) { b->moving = 0; emit b->connectedChanged(); emit b->stateChanged(); }
            if (o.name != d.name || o.icon != d.icon || o.battery != d.battery) emit b->changed();
        });
}
void BluetoothAdapter::done(const QString &id, const QString &op, bool ok, const QString &)
{
    for (QObject *x : m_devices.values()) {
        auto *b = static_cast<BluetoothDevice *>(x);
        if (b->d.id != id) continue;
        if (op == "pair") {
            if (ok && !b->d.paired) { b->d.paired = true; emit b->pairedChanged(); }
            if (b->pairing) { b->pairing = false; emit b->pairingChanged(); }
        } else if (b->moving) { b->moving = 0; emit b->stateChanged(); }
    }
}
Bluetooth::Bluetooth(QObject *p) : QObject(p)
{
    connect(Bus::get(), &Bus::bluetoothChanged, this, &Bluetooth::update);
    connect(Bus::get(), &Bus::bluetoothDone, &m_adapter, &BluetoothAdapter::done);
    update();
}
void Bluetooth::update()
{
    const auto s = platform::bluetooth();
    m_adapter.apply(s);
    if (s.present != m_present) {
        m_present = s.present;
        if (m_present) m_adapters.insert(&m_adapter); else m_adapters.remove(&m_adapter);
        emit defaultAdapterChanged();
    }
}

// ── Idle ────────────────────────────────────────────────────────────────────
IdleMonitor::IdleMonitor(QObject *p) : QObject(p)
{
    connect(&m_timer, &QTimer::timeout, this, &IdleMonitor::tick);
    m_timer.start(500);
}
void IdleMonitor::tick()
{
    const bool now = m_enabled && m_timeout > 0 && platform::idleMs() >= m_timeout * 1000;
    if (now != m_idle) { m_idle = now; emit isIdleChanged(); }
}

// ── Applications ────────────────────────────────────────────────────────────
DesktopEntries::DesktopEntries(QObject *p) : QObject(p)
{
    m_rescan.setSingleShot(true); m_rescan.setInterval(1500);
    connect(&m_rescan, &QTimer::timeout, this, &DesktopEntries::rescan);
    connect(Bus::get(), &Bus::appsChanged, &m_rescan, qOverload<>(&QTimer::start));
    rescan();
}
// An icon of the theme for a Windows app, by its name and its program's.
static QString themeIcon(const platform::AppInfo &a)
{
    static const QHash<QString, QString> special = {
        {"files", "org.gnome.Nautilus"}, {"file explorer", "org.gnome.Nautilus"}, {"visual studio code", "visual-studio-code"}, {"windows terminal", "kitty"}, {"terminal", "kitty"},
        {"command prompt", "utilities-terminal"}, {"windows powershell", "utilities-terminal"}, {"settings", "org.gnome.Settings"}, {"control panel", "org.gnome.Settings"},
        {"calculator", "org.gnome.Calculator"}, {"microsoft edge", "microsoft-edge"}, {"google chrome", "google-chrome"}, {"calendar", "org.gnome.Calendar"},
        {"clock", "org.gnome.clocks"}, {"camera", "org.gnome.Snapshot"}, {"photos", "org.gnome.Loupe"}, {"notepad", "org.gnome.TextEditor"},
        {"microsoft store", "org.gnome.Software"}, {"task manager", "org.gnome.SystemMonitor"}, {"media player", "org.gnome.Music"}, {"paint", "org.kde.kolourpaint"},
        {"weather", "org.gnome.Weather"}, {"maps", "org.gnome.Maps"}, {"mail", "org.gnome.Geary"}, {"outlook", "org.gnome.Geary"}, {"snipping tool", "org.gnome.Screenshot"},
        {"sound recorder", "org.gnome.SoundRecorder"}, {"registry editor", "ca.desrt.dconf-editor"}, {"brave", "brave-browser"}, {"firefox", "firefox"}, {"steam", "steam"},
        {"spotify", "spotify"}, {"discord", "discord"}, {"telegram", "telegram"}, {"telegram desktop", "telegram"}, {"obs studio", "com.obsproject.Studio"}, {"vlc media player", "vlc"},
        {"virtual machine manager", "virt-manager"}, {"gimp", "gimp"}, {"blender", "blender"}, {"krita", "krita"}, {"inkscape", "inkscape"},
    };
    const QString name = a.name.toLower();
    if (special.contains(name) && !icons::find(special[name], 48).isEmpty()) return special[name];
    QStringList tries = {name, QString(name).replace(' ', '-'), QString(name).remove(' '), QFileInfo(a.target).completeBaseName().toLower(), a.cls.toLower()};
    for (const QString &t : tries)
        if (t.size() > 2 && !icons::find(t, 48).isEmpty()) return t;
    return {};
}
void DesktopEntries::rescan()
{
    QList<QObject *> list;
    const QList<QObject *> before = m_apps.values();
    QHash<QString, DesktopEntry *> old;
    for (QObject *o : before) old.insert(static_cast<DesktopEntry *>(o)->id, static_cast<DesktopEntry *>(o));
    for (platform::AppInfo a : platform::installedApps()) {
        if (a.name == "Astral") continue; // that's us
        if (a.name == "Astral Files") a.name = "Files";
        if (DesktopEntry *e = old.take(a.id)) { list << e; continue; }
        auto *e = new DesktopEntry(this);
        e->id = a.id; e->name = a.name; e->comment = a.comment; e->genericName = a.comment; e->startupClass = a.cls;
        const QString themed = themeIcon(a);
        e->icon = !themed.isEmpty() ? themed : !a.icon.isEmpty() ? a.icon : "app:" + a.id;
        e->command = {"astral-launch", a.id};
        e->exec = "astral-launch \"" + a.id + "\"";
        if (!a.folder.isEmpty()) e->categories << a.folder;
        list << e;
    }
    m_apps.setAll(list);
    for (DesktopEntry *e : std::as_const(old)) e->deleteLater();
}

template<class T> static QObject *make(QQmlEngine *, QJSEngine *) { return new T; }

void registerServices()
{
    qmlRegisterType<IdleMonitor>("Quickshell.Wayland", 1, 0, "IdleMonitor");
    const char *pw = "Quickshell.Services.Pipewire";
    qmlRegisterSingletonType<Pipewire>(pw, 1, 0, "Pipewire", make<Pipewire>);
    qmlRegisterType<PwObjectTracker>(pw, 1, 0, "PwObjectTracker");
    qmlRegisterUncreatableType<PwNode>(pw, 1, 0, "PwNode", "");
    qmlRegisterUncreatableType<PwNodeAudio>(pw, 1, 0, "PwNodeAudio", "");
    const char *mp = "Quickshell.Services.Mpris";
    qmlRegisterSingletonType<Mpris>(mp, 1, 0, "Mpris", make<Mpris>);
    qmlRegisterSingletonType<MprisPlaybackState>(mp, 1, 0, "MprisPlaybackState", make<MprisPlaybackState>);
    qmlRegisterSingletonType<MprisLoopState>(mp, 1, 0, "MprisLoopState", make<MprisLoopState>);
    qmlRegisterUncreatableType<MprisPlayer>(mp, 1, 0, "MprisPlayer", "");
    const char *up = "Quickshell.Services.UPower";
    qmlRegisterSingletonType<UPower>(up, 1, 0, "UPower", make<UPower>);
    qmlRegisterSingletonType<PowerProfiles>(up, 1, 0, "PowerProfiles", make<PowerProfiles>);
    qmlRegisterSingletonType<UPowerDeviceState>(up, 1, 0, "UPowerDeviceState", make<UPowerDeviceState>);
    qmlRegisterSingletonType<UPowerDeviceType>(up, 1, 0, "UPowerDeviceType", make<UPowerDeviceType>);
    qmlRegisterSingletonType<PowerProfile>(up, 1, 0, "PowerProfile", make<PowerProfile>);
    qmlRegisterUncreatableType<UPowerDevice>(up, 1, 0, "UPowerDevice", "");
    const char *tr = "Quickshell.Services.SystemTray";
    qmlRegisterSingletonType<SystemTray>(tr, 1, 0, "SystemTray", make<SystemTray>);
    qmlRegisterSingletonType<SystemTrayStatus>(tr, 1, 0, "Status", make<SystemTrayStatus>);
    qmlRegisterSingletonType<SystemTrayStatus>(tr, 1, 0, "SystemTrayStatus", make<SystemTrayStatus>);
    qmlRegisterUncreatableType<SystemTrayItem>(tr, 1, 0, "SystemTrayItem", "");
    const char *no = "Quickshell.Services.Notifications";
    qmlRegisterType<NotificationServer>(no, 1, 0, "NotificationServer");
    qmlRegisterUncreatableType<Notification>(no, 1, 0, "Notification", "");
    qmlRegisterUncreatableType<NotificationAction>(no, 1, 0, "NotificationAction", "");
    qmlRegisterSingletonType<NotificationUrgency>(no, 1, 0, "NotificationUrgency", make<NotificationUrgency>);
    qmlRegisterSingletonType<NotificationCloseReason>(no, 1, 0, "NotificationCloseReason", make<NotificationCloseReason>);
    qmlRegisterUncreatableType<Retainable>("Quickshell", 1, 0, "Retainable", "");
    const char *pa = "Quickshell.Services.Pam";
    qmlRegisterType<PamContext>(pa, 1, 0, "PamContext");
    qmlRegisterSingletonType<PamResult>(pa, 1, 0, "PamResult", make<PamResult>);
    qmlRegisterSingletonType<PamError>(pa, 1, 0, "PamError", make<PamError>);
    const char *bt = "Quickshell.Bluetooth";
    qmlRegisterSingletonType<Bluetooth>(bt, 1, 0, "Bluetooth", make<Bluetooth>);
    qmlRegisterSingletonType<BluetoothAdapterState>(bt, 1, 0, "BluetoothAdapterState", make<BluetoothAdapterState>);
    qmlRegisterSingletonType<BluetoothDeviceState>(bt, 1, 0, "BluetoothDeviceState", make<BluetoothDeviceState>);
    qmlRegisterUncreatableType<BluetoothAdapter>(bt, 1, 0, "BluetoothAdapter", "");
    qmlRegisterUncreatableType<BluetoothDevice>(bt, 1, 0, "BluetoothDevice", "");
}
