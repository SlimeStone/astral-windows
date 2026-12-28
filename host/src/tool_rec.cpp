// wf-recorder and the shell's scripts/screenrecord in one: the monitor the
// pointer is on into an MP4 (H.264 by the graphics card when it can), with
// what the speakers play.
//     screenrecord start|toggle [sound|mute] | stop
//     wf-recorder -f FILE (as the config's ALT+R does)
#include "tools.h"
#include <audioclient.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mmdeviceapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <algorithm>
#include <atomic>
#include <ctime>
#include <fstream>
#include <mutex>
#include <thread>

static const wchar_t *STOP = L"Local\\AstralRecordStop", *RUNNING = L"Local\\AstralRecording";
static std::string slashes(std::string p) { std::replace(p.begin(), p.end(), '\\', '/'); return p; }
static std::string statePath() { std::string d = env("XDG_RUNTIME_DIR"); if (d.empty()) d = env("TEMP"); return nativePath(d) + "/quickshell-screenrecord.json"; }
static void state(const std::string &s) { std::ofstream f(wide(statePath()).c_str(), std::ios::binary | std::ios::trunc); f << s << '\n'; }
static bool running() { const HANDLE m = OpenMutexW(SYNCHRONIZE, FALSE, RUNNING); if (m) CloseHandle(m); return m; }
static int stop() { const HANDLE e = OpenEventW(EVENT_MODIFY_STATE, FALSE, STOP); if (!e) return 1; SetEvent(e); CloseHandle(e); return 0; }
static void tell(const std::string &summary, const std::string &body, const std::string &icon, const std::string &more = {})
{
    askHost("notify", {}, nullptr, "{\"app\":\"Screen recording\",\"icon\":" + json(icon) + ",\"summary\":" + json(summary) + ",\"body\":" + json(body) + ",\"expire\":8000" + more + "}");
}

struct Recorder {
    IMFSinkWriter *writer = nullptr; DWORD video = 0, audio = 0; bool hasAudio = false; std::mutex lock;
    LONGLONG start = 0;
    static LONGLONG now() { LARGE_INTEGER f, t; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t); return LONGLONG(double(t.QuadPart) / double(f.QuadPart) * 1e7); }
    void write(DWORD stream, const void *data, DWORD size, LONGLONG at, LONGLONG length)
    {
        IMFMediaBuffer *b = nullptr; IMFSample *s = nullptr; BYTE *p = nullptr;
        if (SUCCEEDED(MFCreateMemoryBuffer(size, &b)) && SUCCEEDED(b->Lock(&p, nullptr, nullptr))) {
            memcpy(p, data, size);
            b->Unlock(); b->SetCurrentLength(size);
            if (SUCCEEDED(MFCreateSample(&s))) { s->AddBuffer(b); s->SetSampleTime(at); s->SetSampleDuration(length); const std::lock_guard g(lock); writer->WriteSample(stream, s); s->Release(); }
        }
        if (b) b->Release();
    }
};
static IAudioClient *speakers(WAVEFORMATEX **fmt)
{
    IMMDeviceEnumerator *en = nullptr; IMMDevice *d = nullptr; IAudioClient *c = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en))) && SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eConsole, &d))
        && SUCCEEDED(d->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void **>(&c))) && SUCCEEDED(c->GetMixFormat(fmt))
        && SUCCEEDED(c->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, 5000000, 0, *fmt, nullptr))) return c;
    if (c) c->Release();
    return nullptr;
}
static std::string record(const std::wstring &file, bool sound, int fps, bool *silent)
{
    MFStartup(MF_VERSION);
    // The monitor
    POINT pt; GetCursorPos(&pt);
    const HMONITOR want = MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY);
    IDXGIFactory1 *fac = nullptr; IDXGIAdapter1 *ad = nullptr; IDXGIOutput *out = nullptr; IDXGIOutput1 *out1 = nullptr;
    ID3D11Device *dev = nullptr; ID3D11DeviceContext *ctx = nullptr; IDXGIOutputDuplication *dup = nullptr; RECT area{};
    CreateDXGIFactory1(IID_PPV_ARGS(&fac));
    for (UINT i = 0; fac && !dup && fac->EnumAdapters1(i, &ad) == S_OK; ++i) {
        for (UINT o = 0; !dup && ad->EnumOutputs(o, &out) == S_OK; ++o) {
            DXGI_OUTPUT_DESC d; out->GetDesc(&d);
            if (d.Monitor == want && SUCCEEDED(D3D11CreateDevice(ad, D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, &ctx)) && SUCCEEDED(out->QueryInterface(IID_PPV_ARGS(&out1)))) { out1->DuplicateOutput(dev, &dup); area = d.DesktopCoordinates; }
            out->Release();
        }
        ad->Release();
    }
    if (!dup) { // some hybrid laptops won't duplicate: GDI copies the screen instead
        MONITORINFO mi{}; mi.cbSize = sizeof mi;
        if (!GetMonitorInfoW(want, &mi)) return "Windows wouldn't share the screen.";
        area = mi.rcMonitor;
    }
    const int W = (area.right - area.left) & ~1, H = (area.bottom - area.top) & ~1;
    D3D11_TEXTURE2D_DESC td{}; td.Width = UINT(area.right - area.left); td.Height = UINT(area.bottom - area.top); td.MipLevels = td.ArraySize = 1; td.Format = DXGI_FORMAT_B8G8R8A8_UNORM; td.SampleDesc.Count = 1; td.Usage = D3D11_USAGE_STAGING; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ID3D11Texture2D *copy = nullptr;
    if (dup) dev->CreateTexture2D(&td, nullptr, &copy);

    Recorder r;
    IMFAttributes *at = nullptr; IMFMediaType *vo = nullptr, *vi = nullptr, *ao = nullptr, *ai = nullptr;
    MFCreateAttributes(&at, 2);
    at->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
    at->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, TRUE);
    if (FAILED(MFCreateSinkWriterFromURL(file.c_str(), nullptr, at, &r.writer))) return "The file couldn't be made.";
    MFCreateMediaType(&vo);
    vo->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video); vo->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
    vo->SetUINT32(MF_MT_AVG_BITRATE, UINT32(std::min(60000000.0, double(W) * H * fps * 0.1))); vo->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    MFSetAttributeSize(vo, MF_MT_FRAME_SIZE, UINT32(W), UINT32(H)); MFSetAttributeRatio(vo, MF_MT_FRAME_RATE, UINT32(fps), 1); MFSetAttributeRatio(vo, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    MFCreateMediaType(&vi);
    vi->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video); vi->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32); vi->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive); vi->SetUINT32(MF_MT_DEFAULT_STRIDE, UINT32(W * 4));
    MFSetAttributeSize(vi, MF_MT_FRAME_SIZE, UINT32(W), UINT32(H)); MFSetAttributeRatio(vi, MF_MT_FRAME_RATE, UINT32(fps), 1); MFSetAttributeRatio(vi, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    if (FAILED(r.writer->AddStream(vo, &r.video)) || FAILED(r.writer->SetInputMediaType(r.video, vi, nullptr))) return "No H.264 encoder here.";
    WAVEFORMATEX *fmt = nullptr;
    IAudioClient *client = sound ? speakers(&fmt) : nullptr;
    IAudioCaptureClient *cap = nullptr;
    if (client && (fmt->nSamplesPerSec == 44100 || fmt->nSamplesPerSec == 48000) && fmt->wBitsPerSample == 32 && SUCCEEDED(client->GetService(__uuidof(IAudioCaptureClient), reinterpret_cast<void **>(&cap)))) {
        MFCreateMediaType(&ao); MFCreateMediaType(&ai);
        for (auto *m : {ao, ai}) { m->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio); m->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, fmt->nSamplesPerSec); m->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2); m->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16); }
        ao->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_AAC); ao->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 24000);
        ai->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM); ai->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 4); ai->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, fmt->nSamplesPerSec * 4);
        r.hasAudio = SUCCEEDED(r.writer->AddStream(ao, &r.audio)) && SUCCEEDED(r.writer->SetInputMediaType(r.audio, ai, nullptr));
    }
    *silent = !r.hasAudio;
    if (FAILED(r.writer->BeginWriting())) return "The encoder wouldn't start.";
    r.start = Recorder::now();

    const HANDLE end = CreateEventW(nullptr, TRUE, FALSE, STOP);
    std::atomic<bool> done{false};
    std::thread ears;
    if (r.hasAudio) ears = std::thread([&] {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        client->Start();
        const int rate = int(fmt->nSamplesPerSec), ch = fmt->nChannels;
        LONGLONG frames = 0; // written so far; gaps (silence) are filled in
        std::vector<short> pcm;
        while (!done) {
            Sleep(10);
            pcm.clear();
            UINT32 n = 0;
            while (SUCCEEDED(cap->GetNextPacketSize(&n)) && n) {
                BYTE *d; UINT32 got; DWORD fl;
                if (FAILED(cap->GetBuffer(&d, &got, &fl, nullptr, nullptr))) break;
                const auto *f = reinterpret_cast<const float *>(d);
                for (UINT32 i = 0; i < got; ++i) for (int c = 0; c < 2; ++c) { const float v = (fl & AUDCLNT_BUFFERFLAGS_SILENT) ? 0 : f[i * UINT32(ch) + UINT32(std::min(c, ch - 1))]; pcm.push_back(short(std::clamp(v, -1.f, 1.f) * 32767)); }
                cap->ReleaseBuffer(got);
            }
            const LONGLONG due = (Recorder::now() - r.start) * rate / 10000000, have = frames + LONGLONG(pcm.size() / 2);
            if (due - have > rate / 5) pcm.insert(pcm.begin(), size_t(due - have) * 2, 0);
            if (pcm.empty()) continue;
            r.write(r.audio, pcm.data(), DWORD(pcm.size() * 2), frames * 10000000 / rate, LONGLONG(pcm.size() / 2) * 10000000 / rate);
            frames += LONGLONG(pcm.size() / 2);
        }
        client->Stop();
    });
    // The frame, as a bitmap GDI can draw the pointer on.
    BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = W; bi.bmiHeader.biHeight = -H; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
    BYTE *px = nullptr;
    const HDC screen = GetDC(nullptr), dc = CreateCompatibleDC(screen);
    const HBITMAP dib = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, reinterpret_cast<void **>(&px), nullptr, 0);
    if (!dib) return "Not enough memory.";
    const HGDIOBJ was = SelectObject(dc, dib);
    const DWORD size = DWORD(W) * DWORD(H) * 4;
    std::vector<BYTE> under;
    const bool gdi = !dup;
    timeBeginPeriod(1);
    std::string error;
    for (LONGLONG n = 0; WaitForSingleObject(end, 0) != WAIT_OBJECT_0; ++n) {
        if (gdi) BitBlt(dc, 0, 0, W, H, screen, area.left, area.top, SRCCOPY | CAPTUREBLT);
        IDXGIResource *res = nullptr; DXGI_OUTDUPL_FRAME_INFO fi; ID3D11Texture2D *tex = nullptr;
        const HRESULT hr = gdi ? S_FALSE : dup->AcquireNextFrame(n ? 0 : 500, &fi, &res);
        if (hr == S_OK) {
            if (fi.LastPresentTime.QuadPart || !n) {
                res->QueryInterface(IID_PPV_ARGS(&tex));
                ctx->CopyResource(copy, tex);
                D3D11_MAPPED_SUBRESOURCE m;
                if (SUCCEEDED(ctx->Map(copy, 0, D3D11_MAP_READ, 0, &m))) { for (int y = 0; y < H; ++y) memcpy(px + size_t(y) * W * 4, static_cast<BYTE *>(m.pData) + size_t(y) * m.RowPitch, size_t(W) * 4); ctx->Unmap(copy, 0); }
                tex->Release();
            }
            res->Release();
            dup->ReleaseFrame();
        } else if (hr == DXGI_ERROR_ACCESS_LOST) { // a mode change, the lock
            dup->Release(); dup = nullptr;
            while (FAILED(out1->DuplicateOutput(dev, &dup)) && WaitForSingleObject(end, 200) != WAIT_OBJECT_0) {}
            if (!dup) break;
        }
        const LONGLONG t = Recorder::now() - r.start;
        // The pointer isn't in the frame: draw it, and put back what was under it.
        CURSORINFO ci{}; ci.cbSize = sizeof ci;
        ICONINFO ii{}; BITMAP bm{};
        RECT spot{};
        if (GetCursorInfo(&ci) && (ci.flags & CURSOR_SHOWING) && ci.hCursor && GetIconInfo(ci.hCursor, &ii)) {
            GetObjectW(ii.hbmColor ? ii.hbmColor : ii.hbmMask, sizeof bm, &bm);
            const int cw = bm.bmWidth, ch = ii.hbmColor ? bm.bmHeight : bm.bmHeight / 2, x = ci.ptScreenPos.x - area.left - int(ii.xHotspot), y = ci.ptScreenPos.y - area.top - int(ii.yHotspot);
            spot = {std::clamp(x, 0, W), std::clamp(y, 0, H), std::clamp(x + cw, 0, W), std::clamp(y + ch, 0, H)};
            if (spot.right > spot.left && spot.bottom > spot.top) {
                under.clear();
                GdiFlush();
                for (int row = spot.top; row < spot.bottom; ++row) under.insert(under.end(), px + (size_t(row) * W + spot.left) * 4, px + (size_t(row) * W + spot.right) * 4);
                DrawIconEx(dc, x, y, ci.hCursor, cw, ch, 0, nullptr, DI_NORMAL);
            } else spot = {};
            DeleteObject(ii.hbmMask);
            if (ii.hbmColor) DeleteObject(ii.hbmColor);
        }
        GdiFlush();
        r.write(r.video, px, size, t, 10000000 / fps);
        const size_t line = size_t(spot.right - spot.left) * 4;
        for (int row = spot.top; row < spot.bottom; ++row) memcpy(px + (size_t(row) * W + spot.left) * 4, under.data() + size_t(row - spot.top) * line, line);
        const LONGLONG next = r.start + (n + 1) * 10000000 / fps - Recorder::now();
        if (next > 0) Sleep(DWORD(next / 10000)); else if (next < -10000000 / fps) n += -next * fps / 10000000;
    }
    SelectObject(dc, was); DeleteObject(dib); DeleteDC(dc); ReleaseDC(nullptr, screen);
    done = true;
    if (ears.joinable()) ears.join();
    if (const HRESULT hr = r.writer->Finalize(); FAILED(hr)) { char code[64]; snprintf(code, sizeof code, "The video couldn't be finished (%08lx).", hr); error = code; }
    r.writer->Release();
    return error;
}
static int go(std::string file, const std::string &mode)
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    CreateMutexW(nullptr, FALSE, RUNNING);
    std::string dir = nativePath(env("RECORDING_DIR").empty() ? "~/Videos/recordings" : env("RECORDING_DIR"));
    if (file.empty()) { char name[64]; const time_t t = time(nullptr); strftime(name, sizeof name, "/recording_%Y%m%d_%H%M%S.mp4", localtime(&t)); file = dir + name; }
    file = nativePath(file);
    dir = slashes(file).substr(0, slashes(file).rfind('/'));
    std::wstring d = wide(dir), f = wide(file);
    for (auto *s : {&d, &f}) std::replace(s->begin(), s->end(), L'/', L'\\');
    SHCreateDirectoryExW(nullptr, d.c_str(), nullptr);
    const long long since = (long long)time(nullptr) * 1000;
    const std::string shown = "/" + slashes(file);
    state("{\"recording\": true, \"pid\": " + std::to_string(GetCurrentProcessId()) + ", \"file\": " + json(shown) + ", \"since\": " + std::to_string(since) + ", \"sound\": " + (mode == "mute" ? "false" : "true") + ", \"source\": \"\"}");
    bool silent = true;
    const std::string why = record(f, mode != "mute", 60, &silent);
    if (!why.empty()) {
        DeleteFileW(f.c_str());
        state("{\"recording\": false, \"file\": \"\", \"error\": " + json(why) + "}");
        tell("Couldn't record the screen", why, "dialog-warning");
        return 1;
    }
    state("{\"recording\": false, \"file\": " + json(shown) + ", \"error\": \"\"}");
    const int secs = int(time(nullptr) - since / 1000);
    char clock[32];
    if (secs >= 3600) snprintf(clock, sizeof clock, "%d:%02d:%02d", secs / 3600, secs % 3600 / 60, secs % 60); else snprintf(clock, sizeof clock, "%d:%02d", secs / 60, secs % 60);
    std::string nice = slashes(file), h = slashes(home());
    if (nice.rfind(h, 0) == 0) nice = "~" + nice.substr(h.size());
    tell("Recording saved", nice + " \xc2\xb7 " + clock + " \xc2\xb7 " + (silent ? "without sound" : "with system sound"), "video-x-generic",
        ",\"actions\":[{\"id\":\"default\",\"text\":\"Play\"},{\"id\":\"play\",\"text\":\"Play\"},{\"id\":\"folder\",\"text\":\"Show in folder\"}],\"hints\":{\"category\":\"x-quickshell.recording\",\"x-quickshell-file\":" + json(shown) + ",\"x-quickshell-dir\":" + json("/" + dir) + "}");
    return 0;
}
int screenrecord(const Args &a)
{
    const std::string cmd = a.empty() ? "" : a[0], mode = a.size() > 1 ? a[1] : "sound";
    if (cmd == "stop") return stop();
    if (cmd == "toggle" && running()) return stop();
    if (cmd == "start" || cmd == "toggle") {
        if (running()) return 0;
        wchar_t me[MAX_PATH * 2]; GetModuleFileNameW(nullptr, me, MAX_PATH * 2);
        std::wstring line = L"\"" + std::wstring(me) + L"\" __record " + wide(mode);
        STARTUPINFOW si{}; si.cb = sizeof si; PROCESS_INFORMATION pi{};
        return CreateProcessW(me, line.data(), nullptr, nullptr, FALSE, DETACHED_PROCESS, nullptr, nullptr, &si, &pi) ? 0 : 1;
    }
    if (cmd == "__record") return go({}, mode);
    std::string file; bool audio = false;
    for (size_t i = 0; i < a.size(); ++i) { if (a[i] == "-f" && i + 1 < a.size()) file = a[i + 1]; if (a[i].rfind("-a", 0) == 0 || a[i].rfind("--audio", 0) == 0) audio = true; }
    if (file.empty()) { fputs("usage: screenrecord start|toggle [sound|mute] | stop\n", stderr); return 2; }
    return running() ? 1 : go(file, audio ? "sound" : "mute");
}
