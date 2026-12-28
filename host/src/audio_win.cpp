// Core Audio as PipeWire's nodes. One thread owns the COM objects; it wakes
// for changes, commands, and every few seconds in case.
#include "win.h"
#include "platform.h"
#include <audioclient.h>
#include <devicetopology.h>
#include <endpointvolume.h>
#include <functiondiscoverykeys_devpkey.h>
#include <ks.h>
#include <ksproxy.h>
#include <mmdeviceapi.h>
#include <QMutex>
#include <atomic>
#include <functional>
#include <map>
#include <thread>

// The interface the Sound settings use to pick the default device.
MIDL_INTERFACE("f8679f50-850a-41cf-9c72-430f290290c8") IPolicyConfig : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetMixFormat() = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDeviceFormat() = 0;
    virtual HRESULT STDMETHODCALLTYPE ResetDeviceFormat() = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDeviceFormat() = 0;
    virtual HRESULT STDMETHODCALLTYPE GetProcessingPeriod() = 0;
    virtual HRESULT STDMETHODCALLTYPE SetProcessingPeriod() = 0;
    virtual HRESULT STDMETHODCALLTYPE GetShareMode() = 0;
    virtual HRESULT STDMETHODCALLTYPE SetShareMode() = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPropertyValue() = 0;
    virtual HRESULT STDMETHODCALLTYPE SetPropertyValue() = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(PCWSTR id, ERole role) = 0;
};
static const GUID CLSID_PolicyConfig = {0x870af99c, 0x171d, 0x4f9e, {0xaf, 0x0d, 0xe6, 0x3d, 0xf4, 0x0c, 0x2b, 0xc9}};
static const GUID IID_PolicyConfig = {0xf8679f50, 0x850a, 0x41cf, {0x9c, 0x72, 0x43, 0x0f, 0x29, 0x02, 0x90, 0xc8}};

namespace platform {
static QMutex s_lock;
static QList<AudioNode> s_nodes;
static std::vector<std::function<void(IMMDeviceEnumerator *)>> s_jobs;
static HANDLE s_wake = nullptr;

namespace {
struct Watch : IMMNotificationClient, IAudioEndpointVolumeCallback {
    ULONG STDMETHODCALLTYPE AddRef() override { return 2; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID i, void **o) override
    {
        if (i == __uuidof(IMMNotificationClient) || i == __uuidof(IUnknown)) *o = static_cast<IMMNotificationClient *>(this);
        else if (i == __uuidof(IAudioEndpointVolumeCallback)) *o = static_cast<IAudioEndpointVolumeCallback *>(this);
        else { *o = nullptr; return E_NOINTERFACE; }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnNotify(PAUDIO_VOLUME_NOTIFICATION_DATA) override { return ping(); }
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { return ping(); }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return ping(); }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return ping(); }
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow, ERole, LPCWSTR) override { return ping(); }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }
    static HRESULT ping() { SetEvent(s_wake); return S_OK; }
};
Watch s_watch;

QString idOf(IMMDevice *d)
{
    PWSTR s = nullptr;
    if (!d || FAILED(d->GetId(&s))) return {};
    const QString r = QString::fromWCharArray(s);
    CoTaskMemFree(s);
    return r;
}
void run()
{
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IMMDeviceEnumerator *en = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en)))) return;
    en->RegisterEndpointNotificationCallback(&s_watch);
    std::map<QString, IAudioEndpointVolume *> volumes;
    for (;;) {
        std::vector<std::function<void(IMMDeviceEnumerator *)>> jobs;
        { QMutexLocker l(&s_lock); jobs.swap(s_jobs); }
        for (auto &j : jobs) j(en);

        QList<AudioNode> now;
        for (EDataFlow flow : {eRender, eCapture}) {
            IMMDevice *def = nullptr;
            en->GetDefaultAudioEndpoint(flow, eMultimedia, &def);
            const QString defId = idOf(def);
            if (def) def->Release();
            IMMDeviceCollection *all = nullptr;
            if (FAILED(en->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, &all))) continue;
            UINT n = 0;
            all->GetCount(&n);
            for (UINT i = 0; i < n; ++i) {
                IMMDevice *d = nullptr;
                if (FAILED(all->Item(i, &d))) continue;
                AudioNode a;
                a.id = a.name = idOf(d);
                a.sink = flow == eRender;
                a.isDefault = a.id == defId;
                IPropertyStore *ps = nullptr;
                if (SUCCEEDED(d->OpenPropertyStore(STGM_READ, &ps))) {
                    PROPVARIANT v; PropVariantInit(&v);
                    if (SUCCEEDED(ps->GetValue(PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR) a.description = QString::fromWCharArray(v.pwszVal);
                    PropVariantClear(&v);
                    ps->Release();
                }
                IAudioEndpointVolume *&vol = volumes[a.id];
                if (!vol && SUCCEEDED(d->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, reinterpret_cast<void **>(&vol))))
                    vol->RegisterControlChangeNotify(&s_watch);
                if (vol) {
                    float f = 0; BOOL m = FALSE;
                    vol->GetMasterVolumeLevelScalar(&f);
                    vol->GetMute(&m);
                    a.volume = f; a.muted = m;
                }
                d->Release();
                now << a;
            }
            all->Release();
        }
        for (auto it = volumes.begin(); it != volumes.end();) { // unplugged
            const bool here = std::any_of(now.begin(), now.end(), [&](const AudioNode &a) { return a.id == it->first; });
            if (here) { ++it; continue; }
            if (it->second) { it->second->UnregisterControlChangeNotify(&s_watch); it->second->Release(); }
            it = volumes.erase(it);
        }
        bool diff;
        {
            QMutexLocker l(&s_lock);
            diff = now.size() != s_nodes.size();
            for (int i = 0; !diff && i < now.size(); ++i)
                diff = now[i].id != s_nodes[i].id || now[i].isDefault != s_nodes[i].isDefault || now[i].muted != s_nodes[i].muted || qAbs(now[i].volume - s_nodes[i].volume) > 0.001;
            s_nodes = now;
        }
        if (diff) QMetaObject::invokeMethod(Bus::get(), &Bus::audioChanged, Qt::QueuedConnection);
        WaitForSingleObject(s_wake, 4000);
    }
}
void job(std::function<void(IMMDeviceEnumerator *)> f)
{
    { QMutexLocker l(&s_lock); s_jobs.push_back(std::move(f)); }
    SetEvent(s_wake);
}
void withVolume(const QString &id, std::function<void(IAudioEndpointVolume *)> f)
{
    job([id, f](IMMDeviceEnumerator *en) {
        IMMDevice *d = nullptr; IAudioEndpointVolume *v = nullptr;
        if (SUCCEEDED(en->GetDevice(LPCWSTR(id.utf16()), &d))) {
            if (SUCCEEDED(d->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, reinterpret_cast<void **>(&v)))) { f(v); v->Release(); }
            d->Release();
        }
    });
}
}

void startAudio()
{
    s_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    std::thread(run).detach();
}
QList<AudioNode> audioNodes() { QMutexLocker l(&s_lock); return s_nodes; }
void setNodeVolume(const QString &id, double v) { withVolume(id, [v](IAudioEndpointVolume *e) { e->SetMasterVolumeLevelScalar(float(qBound(0.0, v, 1.0)), nullptr); }); }
void setNodeMuted(const QString &id, bool m) { withVolume(id, [m](IAudioEndpointVolume *e) { e->SetMute(m, nullptr); }); }
void setDefaultNode(const QString &id)
{
    job([id](IMMDeviceEnumerator *) {
        IPolicyConfig *p = nullptr;
        if (FAILED(CoCreateInstance(CLSID_PolicyConfig, nullptr, CLSCTX_ALL, IID_PolicyConfig, reinterpret_cast<void **>(&p)))) return;
        for (ERole r : {eConsole, eMultimedia, eCommunications}) p->SetDefaultEndpoint(LPCWSTR(id.utf16()), r);
        p->Release();
    });
}

// Connects or drops a paired headset: the audio driver has a property for it.
bool bluetoothAudio(const QString &address, bool on)
{
    static const GUID set = {0x7fa06c40, 0xb8f6, 0x4c7e, {0x85, 0x56, 0xe8, 0xc3, 0x3a, 0x12, 0xe5, 0x4d}};
    const QString mac = QString(address).remove(':').toLower();
    IMMDeviceEnumerator *en = nullptr; IMMDeviceCollection *all = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en)))) return false;
    bool did = false;
    if (SUCCEEDED(en->EnumAudioEndpoints(eAll, DEVICE_STATEMASK_ALL, &all))) {
        UINT n = 0;
        all->GetCount(&n);
        for (UINT i = 0; i < n; ++i) {
            IMMDevice *d = nullptr, *radio = nullptr; IDeviceTopology *top = nullptr, *peer = nullptr; IConnector *c = nullptr, *to = nullptr; IPart *part = nullptr; IKsControl *ks = nullptr;
            PWSTR id = nullptr;
            if (SUCCEEDED(all->Item(i, &d)) && SUCCEEDED(d->Activate(__uuidof(IDeviceTopology), CLSCTX_ALL, nullptr, reinterpret_cast<void **>(&top)))
                && SUCCEEDED(top->GetConnector(0, &c)) && SUCCEEDED(c->GetConnectedTo(&to)) && SUCCEEDED(to->QueryInterface(__uuidof(IPart), reinterpret_cast<void **>(&part)))
                && SUCCEEDED(part->GetTopologyObjects(&peer)) && SUCCEEDED(peer->GetDeviceId(&id))
                && QString::fromWCharArray(id).toLower().contains(mac)
                && SUCCEEDED(en->GetDevice(id, &radio)) && SUCCEEDED(radio->Activate(__uuidof(IKsControl), CLSCTX_ALL, nullptr, reinterpret_cast<void **>(&ks)))) {
                KSPROPERTY p{};
                p.Set = set;
                p.Id = on ? 0 : 1;
                p.Flags = KSPROPERTY_TYPE_GET;
                ULONG got = 0;
                did |= SUCCEEDED(ks->KsProperty(&p, sizeof p, nullptr, 0, &got));
            }
            if (id) CoTaskMemFree(id);
            for (IUnknown *u : std::initializer_list<IUnknown *>{ks, radio, peer, part, to, c, top, d}) if (u) u->Release();
        }
        all->Release();
    }
    en->Release();
    return did;
}
}
