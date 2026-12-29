// What only the Windows Runtime offers: media sessions, the radios, and
// Bluetooth devices. All of it on two threads that may wait.
#include "win.h"
#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Devices.Bluetooth.h>
#include <winrt/Windows.Devices.Enumeration.h>
#include <winrt/Windows.Devices.Radios.h>
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Media.h>
#include <winrt/Windows.Storage.Streams.h>
#include <setupapi.h>
#include <initguid.h>
#include <devpkey.h>
#include "platform.h"
#include "paths.h"
#include <QRegularExpression>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QMutex>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

using namespace winrt::Windows::Media::Control;
using namespace winrt::Windows::Devices::Enumeration;
using namespace winrt::Windows::Devices::Radios;
using Session = GlobalSystemMediaTransportControlsSession;
using Status = GlobalSystemMediaTransportControlsSessionPlaybackStatus;

namespace platform {
bool bluetoothAudio(const QString &address, bool on);

namespace {
QString q(const winrt::hstring &s) { return QString::fromWCharArray(s.c_str(), int(s.size())); }

// A queue a worker drains; wait() also returns after a while without work.
struct Queue {
    std::mutex m; std::condition_variable c; std::deque<std::function<void()>> jobs; bool poke = false;
    void add(std::function<void()> f) { { std::lock_guard l(m); jobs.push_back(std::move(f)); } c.notify_one(); }
    void ping() { { std::lock_guard l(m); poke = true; } c.notify_one(); }
    void wait(int ms)
    {
        std::unique_lock l(m);
        c.wait_for(l, std::chrono::milliseconds(ms), [&] { return poke || !jobs.empty(); });
        poke = false;
        while (!jobs.empty()) {
            auto f = std::move(jobs.front());
            jobs.pop_front();
            l.unlock();
            try { f(); } catch (const winrt::hresult_error &e) { qWarning() << "winrt:" << q(e.message()); }
            l.lock();
        }
    }
};
Queue s_media, s_radio;
QMutex s_lock;
QList<MediaSession> s_sessions;
BtState s_bt;
bool s_wifi = false, s_hasWifi = false;
GlobalSystemMediaTransportControlsSessionManager s_manager{nullptr};

// ── Media ───────────────────────────────────────────────────────────────────
QString art(const GlobalSystemMediaTransportControlsSessionMediaProperties &p, const QString &key)
{
    const auto ref = p.Thumbnail();
    if (!ref) return {};
    const QString dir = paths::cacheDir() + "/astral/art";
    const QString file = dir + "/" + QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha1).toHex().left(16) + ".img";
    if (!QFile::exists(file)) {
        QDir().mkpath(dir);
        const auto stream = ref.OpenReadAsync().get();
        const uint32_t size = uint32_t(stream.Size());
        if (!size || size > 20'000'000) return {};
        winrt::Windows::Storage::Streams::Buffer buf(size);
        const auto got = stream.ReadAsync(buf, size, winrt::Windows::Storage::Streams::InputStreamOptions::None).get();
        QFile f(file);
        if (!f.open(QIODevice::WriteOnly)) return {};
        f.write(reinterpret_cast<const char *>(got.data()), got.Length());
        f.close();
        // Only the last few covers are kept.
        const auto old = QDir(dir).entryInfoList(QDir::Files, QDir::Time);
        for (int i = 40; i < old.size(); ++i) QFile::remove(old[i].filePath());
    }
    return "file://" + paths::toQml(file);
}
QString appName(const QString &id)
{
    for (const AppInfo &a : installedApps())
        if (!a.id.compare(id, Qt::CaseInsensitive)) return a.name;
    QString n = id.section('!', 0, 0).section('_', 0, 0);
    if (n.endsWith(".exe", Qt::CaseInsensitive)) n.chop(4);
    n = n.section('\\', -1).section('.', -1);
    if (!n.isEmpty()) n[0] = n[0].toUpper();
    return n;
}
void readMedia()
{
    QList<MediaSession> now;
    static QHash<QString, QPair<QString, QString>> covers; // app → track, file
    for (const Session &s : s_manager.GetSessions()) {
        try {
            MediaSession m;
            m.app = q(s.SourceAppUserModelId());
            const auto info = s.GetPlaybackInfo();
            const auto can = info.Controls();
            m.state = info.PlaybackStatus() == Status::Playing ? 1 : info.PlaybackStatus() == Status::Paused ? 2 : 0;
            m.next = can.IsNextEnabled(); m.previous = can.IsPreviousEnabled(); m.play = can.IsPlayEnabled() || can.IsPlayPauseToggleEnabled();
            m.pause = can.IsPauseEnabled() || can.IsPlayPauseToggleEnabled(); m.seek = can.IsPlaybackPositionEnabled();
            m.shuffleOk = can.IsShuffleEnabled(); m.loopOk = can.IsRepeatEnabled();
            if (info.IsShuffleActive()) m.shuffle = info.IsShuffleActive().Value();
            if (info.AutoRepeatMode()) m.loop = int(info.AutoRepeatMode().Value());
            if (info.PlaybackRate()) m.rate = info.PlaybackRate().Value();
            if (m.rate <= 0) m.rate = 1;
            const auto t = s.GetTimelineProperties();
            const auto sec = [](winrt::Windows::Foundation::TimeSpan d) { return std::chrono::duration<double>(d).count(); };
            m.length = sec(t.EndTime() - t.StartTime());
            m.position = sec(t.Position());
            if (m.state == 1 && t.LastUpdatedTime().time_since_epoch().count() > 0) {
                const double ago = std::chrono::duration<double>(winrt::clock::now() - t.LastUpdatedTime()).count();
                if (ago > 0 && ago < 36000) m.position += ago * m.rate;
            }
            if (m.length > 0) m.position = qMin(m.position, m.length);
            const auto p = s.TryGetMediaPropertiesAsync().get();
            if (p) {
                m.title = q(p.Title()); m.artist = q(p.Artist()); m.album = q(p.AlbumTitle()); m.albumArtist = q(p.AlbumArtist());
                const QString key = m.app + '\n' + m.title + '\n' + m.artist + '\n' + m.album;
                auto &c = covers[m.app];
                if (c.first != key || c.second.isEmpty()) { c.second = art(p, key); c.first = key; }
                m.art = c.second;
            }
            if (m.title.isEmpty() && m.state == 0) continue;
            m.name = appName(m.app);
            now << m;
        } catch (const winrt::hresult_error &) {} // it closed meanwhile
    }
    { QMutexLocker l(&s_lock); s_sessions = now; }
    QMetaObject::invokeMethod(Bus::get(), &Bus::mediaChanged, Qt::QueuedConnection);
}
void mediaLoop()
{
    winrt::init_apartment();
    try {
        s_manager = GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get();
    } catch (const winrt::hresult_error &e) {
        qWarning() << "no media sessions:" << q(e.message());
        return;
    }
    s_manager.SessionsChanged([](auto &&, auto &&) { s_media.ping(); });
    s_manager.CurrentSessionChanged([](auto &&, auto &&) { s_media.ping(); });
    for (;;) {
        try { readMedia(); } catch (const winrt::hresult_error &) {}
        bool any;
        { QMutexLocker l(&s_lock); any = !s_sessions.isEmpty(); }
        s_media.wait(any ? 1000 : 3000);
    }
}

// ── Bluetooth and the radios ────────────────────────────────────────────────
const wchar_t *CLASSIC = L"System.Devices.Aep.ProtocolId:=\"{e0cbf06c-cd8b-4647-bb8a-263b43f0f974}\"";
const wchar_t *LE = L"System.Devices.Aep.ProtocolId:=\"{bb7bb05e-5972-42b5-94fc-76eaa7084d49}\"";
winrt::Windows::Foundation::Collections::IVector<winrt::hstring> wanted()
{
    return winrt::single_threaded_vector<winrt::hstring>({L"System.Devices.Aep.DeviceAddress", L"System.Devices.Aep.IsConnected", L"System.Devices.Aep.IsPaired", L"System.Devices.Aep.Category"});
}
template<class T> T prop(const DeviceInformation &d, const wchar_t *name, T fallback)
{
    const auto v = d.Properties().TryLookup(name);
    return v ? winrt::unbox_value_or<T>(v, fallback) : fallback;
}
BtDevice toDevice(const DeviceInformation &d)
{
    BtDevice b;
    b.id = q(d.Id());
    b.name = q(d.Name());
    b.address = q(prop<winrt::hstring>(d, L"System.Devices.Aep.DeviceAddress", L"")).toUpper();
    b.connected = prop<bool>(d, L"System.Devices.Aep.IsConnected", false);
    b.paired = d.Pairing().IsPaired();
    QString cat;
    if (const auto v = d.Properties().TryLookup(L"System.Devices.Aep.Category"))
        if (const auto list = v.try_as<winrt::Windows::Foundation::IReferenceArray<winrt::hstring>>()) {
            winrt::com_array<winrt::hstring> a;
            list.GetStringArray(a);
            for (const auto &s : a) cat += q(s) + ' ';
        }
    static const QList<QPair<const char *, const char *>> icons = {
        {"Headset", "audio-headset"}, {"Headphone", "audio-headphones"}, {"Earbud", "audio-headphones"}, {"Speaker", "audio-card"}, {"Audio", "audio-headphones"},
        {"Phone", "phone"}, {"Computer", "computer"}, {"Laptop", "computer"}, {"Keyboard", "input-keyboard"}, {"Mouse", "input-mouse"}, {"Gam", "input-gaming"},
        {"Pen", "input-tablet"}, {"Printer", "printer"}, {"Camera", "camera-photo"}, {"Display", "video-display"}, {"Network", "network-wireless"}};
    for (const auto &[k, v] : icons)
        if (cat.contains(QLatin1String(k))) { b.icon = v; break; }
    return b;
}
// The battery level Windows itself shows, kept as a property of the device.
QHash<QString, double> batteries()
{
    static const DEVPROPKEY level = {{0x104ea319, 0x6ee2, 0x4701, {0xbd, 0x47, 0x8d, 0xdb, 0xf4, 0x25, 0xbb, 0xe5}}, 2};
    QHash<QString, double> out;
    const HDEVINFO set = SetupDiGetClassDevsW(nullptr, nullptr, nullptr, DIGCF_ALLCLASSES | DIGCF_PRESENT);
    if (set == INVALID_HANDLE_VALUE) return out;
    SP_DEVINFO_DATA d{};
    d.cbSize = sizeof d;
    for (DWORD i = 0; SetupDiEnumDeviceInfo(set, i, &d); ++i) {
        DEVPROPTYPE type = 0; BYTE v = 0;
        if (!SetupDiGetDevicePropertyW(set, &d, &level, &type, &v, 1, nullptr, 0) || type != DEVPROP_TYPE_BYTE) continue;
        wchar_t id[512];
        if (!SetupDiGetDeviceInstanceIdW(set, &d, id, 512, nullptr)) continue;
        static const QRegularExpression mac("(?:DEV_|&)([0-9A-F]{12})(?:_|\\\\|&|$)", QRegularExpression::CaseInsensitiveOption);
        const auto m = mac.match(QString::fromWCharArray(id));
        if (m.hasMatch()) out[m.captured(1).toUpper()] = v / 100.0;
    }
    SetupDiDestroyDeviceInfoList(set);
    return out;
}
DeviceWatcher s_scan[2] = {nullptr, nullptr};
QHash<QString, BtDevice> s_found; // by address, while scanning
ULONGLONG s_scanUntil = 0;

void stopScan()
{
    for (auto &w : s_scan) {
        if (w && (w.Status() == DeviceWatcherStatus::Started || w.Status() == DeviceWatcherStatus::EnumerationCompleted)) w.Stop();
        w = nullptr;
    }
    s_scanUntil = 0;
}
void startScan()
{
    stopScan();
    { QMutexLocker l(&s_lock); s_found.clear(); }
    int i = 0;
    for (const wchar_t *proto : {CLASSIC, LE}) {
        auto w = DeviceInformation::CreateWatcher(proto, wanted(), DeviceInformationKind::AssociationEndpoint);
        w.Added([](const DeviceWatcher &, const DeviceInformation &d) {
            const BtDevice b = toDevice(d);
            if (b.paired || b.name.isEmpty() || b.address.isEmpty()) return;
            { QMutexLocker l(&s_lock); s_found[b.address] = b; }
            s_radio.ping();
        });
        w.Updated([](auto &&, auto &&) {}); // must be there for the watcher to go on
        w.Removed([](auto &&, auto &&) {});
        w.EnumerationCompleted([](auto &&, auto &&) {});
        w.Start();
        s_scan[i++] = w;
    }
    s_scanUntil = GetTickCount64() + 30000;
}
// Paired devices. Asking for a list takes Windows half a minute for each
// protocol; a watcher tells what it knows at once, and what changes.
DeviceWatcher s_pairs[2] = {nullptr, nullptr};
std::map<std::wstring, DeviceInformation> s_paired; // under s_lock
void watchPaired()
{
    const wchar_t *protos[2] = {CLASSIC, LE};
    for (int i = 0; i < 2; ++i) {
        if (s_pairs[i] && s_pairs[i].Status() != DeviceWatcherStatus::Aborted && s_pairs[i].Status() != DeviceWatcherStatus::Stopped) continue;
        auto w = DeviceInformation::CreateWatcher(winrt::hstring(protos[i]) + L" AND System.Devices.Aep.IsPaired:=System.StructuredQueryType.Boolean#True", wanted(), DeviceInformationKind::AssociationEndpoint);
        w.Added([](const DeviceWatcher &, const DeviceInformation &d) { { QMutexLocker l(&s_lock); s_paired.insert_or_assign(std::wstring(d.Id()), d); } s_radio.ping(); });
        w.Updated([](const DeviceWatcher &, const DeviceInformationUpdate &u) {
            { QMutexLocker l(&s_lock); if (const auto it = s_paired.find(std::wstring(u.Id())); it != s_paired.end()) it->second.Update(u); }
            s_radio.ping();
        });
        w.Removed([](const DeviceWatcher &, const DeviceInformationUpdate &u) { { QMutexLocker l(&s_lock); s_paired.erase(std::wstring(u.Id())); } s_radio.ping(); });
        w.Start();
        s_pairs[i] = w;
    }
}
void radioLoop()
{
    winrt::init_apartment();
    for (int round = 0;; ++round) {
        BtState n;
        bool wifi = false, hasWifi = false;
        try {
            for (const Radio &r : Radio::GetRadiosAsync().get()) {
                if (r.Kind() == RadioKind::Bluetooth) { n.present = true; n.enabled = r.State() == RadioState::On; n.name = q(r.Name()); }
                if (r.Kind() == RadioKind::WiFi) { hasWifi = true; wifi = r.State() == RadioState::On; }
            }
            if (s_scanUntil && GetTickCount64() > s_scanUntil) stopScan();
            n.discovering = s_scanUntil != 0;
            if (n.enabled) {
                const auto levels = batteries();
                watchPaired();
                std::vector<DeviceInformation> paired;
                { QMutexLocker l(&s_lock); for (const auto &[id, d] : s_paired) paired.push_back(d); }
                for (const DeviceInformation &d : paired) {
                    BtDevice b = toDevice(d);
                    const auto same = [&](const BtDevice &o) { return o.address == b.address; };
                    if (b.address.isEmpty() || std::any_of(n.devices.begin(), n.devices.end(), same)) continue;
                    b.battery = levels.value(QString(b.address).remove(':'), -1);
                    n.devices << b;
                }
                QMutexLocker l(&s_lock);
                for (const BtDevice &b : std::as_const(s_found))
                    if (std::none_of(n.devices.begin(), n.devices.end(), [&](const BtDevice &o) { return o.address == b.address; })) n.devices << b;
            }
        } catch (const winrt::hresult_error &e) {
            if (round == 0) qWarning() << "radios:" << q(e.message());
        }
        {
            QMutexLocker l(&s_lock);
            wchar_t host[256]; DWORD len = 256;
            GetComputerNameExW(ComputerNameDnsHostname, host, &len);
            n.name = QString::fromWCharArray(host);
            s_bt = n; s_wifi = wifi; s_hasWifi = hasWifi;
        }
        QMetaObject::invokeMethod(Bus::get(), &Bus::bluetoothChanged, Qt::QueuedConnection);
        s_radio.wait(n.discovering ? 1500 : 4000);
    }
}
void done(const QString &id, const QString &op, bool ok, const QString &why = {})
{
    QMetaObject::invokeMethod(Bus::get(), [=] { emit Bus::get()->bluetoothDone(id, op, ok, why); }, Qt::QueuedConnection);
    s_radio.ping();
}
void pairDevice(const QString &id)
{
    const auto info = DeviceInformation::CreateFromIdAsync(winrt::hstring(id.toStdWString()), nullptr, DeviceInformationKind::AssociationEndpoint).get();
    const auto custom = info.Pairing().Custom();
    custom.PairingRequested([](const DeviceInformationCustomPairing &, const DevicePairingRequestedEventArgs &e) {
        const std::wstring name = e.DeviceInformation().Name().c_str(), pin = e.Pin().c_str();
        const auto ask = [&](const std::wstring &text, UINT kind) { return MessageBoxW(nullptr, text.c_str(), name.c_str(), kind | MB_TOPMOST | MB_SETFOREGROUND); };
        switch (e.PairingKind()) {
        case DevicePairingKinds::ConfirmPinMatch:
            if (ask(L"Does the device show this code?\n\n" + pin, MB_YESNO | MB_ICONQUESTION) == IDYES) e.Accept();
            break;
        case DevicePairingKinds::DisplayPin: {
            const auto wait = e.GetDeferral();
            e.Accept();
            wait.Complete();
            ask(L"Type this code on the device:\n\n" + pin, MB_OK | MB_ICONINFORMATION);
            break;
        }
        case DevicePairingKinds::ProvidePin: e.Accept(L"0000"); break;
        default: e.Accept();
        }
    });
    const auto r = custom.PairAsync(DevicePairingKinds::ConfirmOnly | DevicePairingKinds::ConfirmPinMatch | DevicePairingKinds::DisplayPin | DevicePairingKinds::ProvidePin).get();
    const bool ok = r.Status() == DevicePairingResultStatus::Paired || r.Status() == DevicePairingResultStatus::AlreadyPaired;
    done(id, "pair", ok, ok ? QString() : "Pairing failed");
}
void setRadioState(RadioKind kind, bool on)
{
    for (const Radio &r : Radio::GetRadiosAsync().get())
        if (r.Kind() == kind) r.SetStateAsync(on ? RadioState::On : RadioState::Off).get();
}
}

void startWinRt()
{
    std::thread(mediaLoop).detach();
    std::thread(radioLoop).detach();
}
QList<MediaSession> mediaSessions() { QMutexLocker l(&s_lock); return s_sessions; }
void mediaCommand(const QString &app, const QString &what, double arg)
{
    if (what == "raise") { launchApp(app); return; }
    s_media.add([=] {
        if (!s_manager) return;
        for (const Session &s : s_manager.GetSessions()) {
            if (q(s.SourceAppUserModelId()) != app) continue;
            if (what == "play") s.TryPlayAsync().get();
            else if (what == "pause") s.TryPauseAsync().get();
            else if (what == "toggle") s.TryTogglePlayPauseAsync().get();
            else if (what == "stop") s.TryStopAsync().get();
            else if (what == "next") s.TrySkipNextAsync().get();
            else if (what == "previous") s.TrySkipPreviousAsync().get();
            else if (what == "seek") s.TryChangePlaybackPositionAsync(int64_t(arg * 1e7)).get();
            else if (what == "shuffle") s.TryChangeShuffleActiveAsync(arg != 0).get();
            else if (what == "loop") s.TryChangeAutoRepeatModeAsync(winrt::Windows::Media::MediaPlaybackAutoRepeatMode(int(arg))).get();
            break;
        }
    });
}
BtState bluetooth() { QMutexLocker l(&s_lock); return s_bt; }
void bluetoothCommand(const QString &what, const QString &id)
{
    if (what == "pair") { // may wait for an answer: not on the shared thread
        std::thread([id] {
            winrt::init_apartment();
            try { pairDevice(id); } catch (const winrt::hresult_error &e) { done(id, "pair", false, q(e.message())); }
        }).detach();
        return;
    }
    s_radio.add([=] {
        if (what == "enable" || what == "disable") setRadioState(RadioKind::Bluetooth, what == "enable");
        else if (what == "discover") startScan();
        else if (what == "stop") stopScan();
        else if (what == "forget") {
            const auto info = DeviceInformation::CreateFromIdAsync(winrt::hstring(id.toStdWString()), nullptr, DeviceInformationKind::AssociationEndpoint).get();
            info.Pairing().UnpairAsync().get();
        } else if (what == "connect" || what == "disconnect") {
            QString address;
            { QMutexLocker l(&s_lock); for (const BtDevice &b : std::as_const(s_bt.devices)) if (b.id == id) address = b.address; }
            const bool ok = bluetoothAudio(address, what == "connect");
            done(id, what, ok, ok ? QString() : "Windows connects this device by itself");
        }
    });
}
bool radioOn(const QString &kind, bool *present)
{
    QMutexLocker l(&s_lock);
    if (present) *present = kind == "wifi" ? s_hasWifi : s_bt.present;
    return kind == "wifi" ? s_wifi : s_bt.enabled;
}
void setRadio(const QString &kind, bool on)
{
    { QMutexLocker l(&s_lock); if (kind == "wifi") s_wifi = on; else s_bt.enabled = on; }
    s_radio.add([=] { setRadioState(kind == "wifi" ? RadioKind::WiFi : RadioKind::Bluetooth, on); });
}
}
