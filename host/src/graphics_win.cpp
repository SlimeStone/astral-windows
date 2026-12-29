// Two Direct3D devices for all windows of the shell.
//
// Qt gives each window its own, and each costs some 30 MB of driver memory and
// two dozen driver threads. With all windows drawn on the main thread (the
// "basic" render loop, set in main.cpp) they can share.
//
// The driver never returns the memory a device has once grown to, only the
// device's end does. So what's always there (the bar, the wallpaper…) has one,
// and the panels built when they open have another, which goes with the last of them.
#include "paths.h"
#include "platform.h"
#include "win.h"
#include <QCoreApplication>
#include <QDebug>
#include <QFile>
#include <QHash>
#include <QQuickGraphicsDevice>
#include <QQuickWindow>
#include <QSaveFile>
#include <QTimer>
#include <d3d11.h>
#include <dxgi1_3.h>
#include <rhi/qrhi.h>

namespace platform {
namespace {
struct Device {
    QRhi *rhi = nullptr;
    ID3D11Device *device = nullptr;
    ID3D11DeviceContext *context = nullptr;
    int windows = 0;
    qsizetype saved = 0;

    // Compiled shaders, so that no start and no panel has to compile them again.
    static QString shaders() { return paths::cacheDir() + "/astral/shaders.bin"; }

    bool open()
    {
        // The driver's own worker threads speed up games; for these few rectangles they only take memory.
        const UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_PREVENT_INTERNAL_THREADING_OPTIMIZATIONS;
        const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
        if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels, 2, D3D11_SDK_VERSION, &device, nullptr, &context))) return false;
        QRhiD3D11InitParams params;
        QRhiD3D11NativeHandles handles;
        handles.dev = device;
        handles.context = context;
        rhi = QRhi::create(QRhi::D3D11, &params, QRhi::EnablePipelineCacheDataSave, &handles);
        if (!rhi) { close(); return false; }
        QFile f(shaders());
        if (f.open(QIODevice::ReadOnly)) {
            const QByteArray data = f.readAll();
            saved = data.size();
            rhi->setPipelineCacheData(data);
        }
        return true;
    }
    void save()
    {
        const QByteArray data = rhi->pipelineCacheData();
        if (data.size() <= saved) return; // nothing new
        QSaveFile f(shaders());
        if (f.open(QIODevice::WriteOnly) && f.write(data) == data.size() && f.commit()) saved = data.size();
    }
    void trim()
    {
        context->ClearState();
        context->Flush();
        IDXGIDevice3 *dxgi = nullptr;
        if (SUCCEEDED(device->QueryInterface(__uuidof(IDXGIDevice3), reinterpret_cast<void **>(&dxgi)))) { dxgi->Trim(); dxgi->Release(); }
    }
    void close()
    {
        delete rhi;
        rhi = nullptr;
        if (context) { context->ClearState(); context->Flush(); context->Release(); context = nullptr; }
        if (device) { device->Release(); device = nullptr; }
    }
};
Device s_always, s_panels;
bool s_started = false; // from here on, new windows are panels
QHash<QObject *, Device *> s_users;
}

void shareGraphics()
{
    if (s_always.rhi) return;
    if (!s_always.open()) {
        qWarning() << "no shared graphics device; every window gets its own";
        return;
    }
    // Qt replaces a device of its own when the driver restarts, but not one it
    // was given. The guard gives Windows back and starts the shell again.
    auto *watch = new QTimer(qApp);
    QObject::connect(watch, &QTimer::timeout, [] {
        const HRESULT gone = s_always.device->GetDeviceRemovedReason();
        if (gone == S_OK && !qEnvironmentVariableIsSet("ASTRAL_LOSE_DEVICE")) return;
        qCritical() << "the graphics driver restarted, and so does the shell" << Qt::hex << quint32(gone);
        TerminateProcess(GetCurrentProcess(), 5);
    });
    watch->start(qEnvironmentVariableIsSet("ASTRAL_LOSE_DEVICE") ? 20000 : 2000);
}

void useSharedGraphics(QQuickWindow *w, bool panel)
{
    if (!s_always.rhi) return;
    Device &d = (panel || s_started) && (s_panels.rhi || s_panels.open()) ? s_panels : s_always;
    ++d.windows;
    s_users.insert(w, &d);
    QObject::connect(w, &QObject::destroyed, qApp, &leaveSharedGraphics);
    w->setGraphicsDevice(QQuickGraphicsDevice::fromRhi(d.rhi));
}
void leaveSharedGraphics(QObject *w)
{
    if (Device *d = s_users.take(w)) --d->windows;
}

// Between frames only.
void trimGraphics()
{
    if (!s_always.rhi || s_always.rhi->isRecordingFrame() || (s_panels.rhi && s_panels.rhi->isRecordingFrame())) return;
    s_started = true;
    s_always.save();
    s_always.trim();
    if (!s_panels.rhi) return;
    s_panels.save();
    if (s_panels.windows > 0) s_panels.trim();
    else s_panels.close();
}
}
