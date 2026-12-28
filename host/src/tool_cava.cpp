// cava: reads the same config, listens to what the speakers play, and prints
// the same "12;40;…;" lines. The maths follow cava's own cavacore
// (MIT, Karl Stavestrand), so the bars move the way they do on Linux.
#include "tools.h"
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <cmath>
#include <complex>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>

static const double PI2 = 6.283185307179586;

struct Core {
    int bars, rate;
    int size, bassSize;
    double noise, sens = 1, framerate = 75;
    bool sensInit = true, autosens = true;
    int frameSkip = 1;
    std::vector<double> in, window, bassWindow, cut, eq, fall, mem, peak, prev;
    std::vector<int> lo, hi;
    int bassBars = 0;

    Core(int n, int r, double noiseReduction, bool as, int low, int high) : bars(n), rate(r), noise(noiseReduction), autosens(as)
    {
        size = 512;
        if (rate > 8125 && rate <= 16250) size *= 2;
        else if (rate > 16250 && rate <= 32500) size *= 4;
        else if (rate > 32500 && rate <= 75000) size *= 8;
        else if (rate > 75000 && rate <= 150000) size *= 16;
        else if (rate > 150000 && rate <= 300000) size *= 32;
        else if (rate > 300000) size *= 64;
        bassSize = size * 2;
        in.assign(size_t(bassSize), 0);
        for (int i = 0; i < size; ++i) window.push_back(0.5 * (1 - cos(PI2 * i / (size - 1))));
        for (int i = 0; i < bassSize; ++i) bassWindow.push_back(0.5 * (1 - cos(PI2 * i / (bassSize - 1))));
        fall.assign(size_t(bars), 0); mem = peak = prev = fall;
        cut.assign(size_t(bars + 1), 0); eq = cut;
        lo.assign(size_t(bars + 1), 0); hi = lo;
        const double k = log10(double(low) / high) / (1.0 / (bars + 1) - 1), bassCut = 100;
        std::vector<double> rel(size_t(bars + 1));
        bool first = true;
        for (int i = 0; i <= bars; ++i) {
            const size_t n1 = size_t(i);
            cut[n1] = high * pow(10, -k + (i + 1.0) / (bars + 1.0) * k);
            if (i > 0 && cut[n1 - 1] >= cut[n1] && cut[n1 - 1] > bassCut) cut[n1] = cut[n1 - 1] + (cut[n1 - 1] - cut[n1 - 2]);
            rel[n1] = cut[n1] / (rate / 2.0);
            eq[n1] = cut[n1] / pow(2, 28);
            const bool bass = cut[n1] < bassCut;
            const int sz = bass ? bassSize : size;
            eq[n1] /= log2(sz);
            lo[n1] = int(rel[n1] * (sz / 2));
            if (bass) { ++bassBars; if (bassBars > 1) first = false; if (lo[n1] > sz / 2) lo[n1] = sz / 2; }
            else if (i == bassBars) {
                first = true;
                if (i > 0) hi[n1 - 1] = int(rel[n1] * (bassSize / 2)) - 1; // the last bass bar ends in its own transform
            } else first = false;
            if (i > 0) {
                if (!first) {
                    hi[n1 - 1] = lo[n1] - 1;
                    if (lo[n1] <= lo[n1 - 1]) { // pushed up so that no two bars share a line
                        if (lo[n1 - 1] + 1 < sz / 2 + 1) { lo[n1] = lo[n1 - 1] + 1; hi[n1 - 1] = lo[n1] - 1; cut[n1] = (lo[n1] / (sz / 2.0)) * (rate / 2.0); }
                    }
                } else if (hi[n1 - 1] < lo[n1 - 1]) hi[n1 - 1] = lo[n1 - 1];
            }
        }
    }
    static void fft(std::vector<std::complex<double>> &a)
    {
        const size_t n = a.size();
        for (size_t i = 1, j = 0; i < n; ++i) { size_t b = n >> 1; for (; j & b; b >>= 1) j ^= b; j ^= b; if (i < j) std::swap(a[i], a[j]); }
        for (size_t len = 2; len <= n; len <<= 1) {
            const std::complex<double> w = std::polar(1.0, -PI2 / double(len));
            for (size_t i = 0; i < n; i += len) {
                std::complex<double> f = 1;
                for (size_t j = 0; j < len / 2; ++j, f *= w) { const auto u = a[i + j], v = a[i + j + len / 2] * f; a[i + j] = u + v; a[i + j + len / 2] = u - v; }
            }
        }
    }
    std::vector<double> run(const std::vector<double> &fresh)
    {
        bool silent = true;
        const int n = int(std::min(fresh.size(), in.size()));
        if (n > 0) {
            framerate -= framerate / 64;
            framerate += double(rate * frameSkip) / n / 64;
            frameSkip = 1;
            for (int i = bassSize - 1; i >= n; --i) in[size_t(i)] = in[size_t(i - n)];
            for (int i = 0; i < n; ++i) { in[size_t(n - i - 1)] = fresh[size_t(i)]; if (fresh[size_t(i)] != 0) silent = false; }
        } else ++frameSkip;
        std::vector<std::complex<double>> bass(size_t(bassSize), 0), mid(size_t(size), 0);
        for (int i = 0; i < bassSize; ++i) bass[size_t(i)] = bassWindow[size_t(i)] * in[size_t(i)];
        for (int i = 0; i < size; ++i) mid[size_t(i)] = window[size_t(i)] * in[size_t(i)];
        fft(bass); fft(mid);
        std::vector<double> out(size_t(bars), 0);
        for (int b = 0; b < bars; ++b) {
            const size_t k = size_t(b);
            double t = 0;
            for (int i = lo[k]; i <= hi[k]; ++i) t += b < bassBars ? std::abs(bass[size_t(i)]) : std::abs(mid[size_t(i)]);
            out[k] = t / (hi[k] - lo[k] + 1) * eq[k];
        }
        bool over = false;
        double g = pow(60 / framerate, 2.5) * 1.54 / std::max(noise, 0.1);
        if (g < 1) g = 1;
        for (size_t k = 0; k < out.size(); ++k) {
            if (autosens) out[k] *= sens;
            if (out[k] < prev[k] && noise > 0.1) { out[k] = std::max(0.0, peak[k] * (1.0 - fall[k] * fall[k] * g)); fall[k] += 0.028; }
            else { peak[k] = out[k]; fall[k] = 0; }
            prev[k] = out[k];
            out[k] = mem[k] * noise + out[k];
            mem[k] = out[k];
            if (autosens && out[k] > 1.0) { over = true; }
        }
        if (autosens) {
            if (over) { sens *= 0.98; sensInit = false; }
            else if (!silent) { sens *= 1.001; if (sensInit) sens *= 1.1; }
        }
        return out;
    }
};

static std::map<std::string, std::string> readConfig(const Args &a)
{
    std::map<std::string, std::string> c;
    std::string text;
    std::string file = "/dev/stdin";
    for (size_t i = 0; i + 1 < a.size(); ++i) if (a[i] == "-p") file = a[i + 1];
    if (file == "/dev/stdin" || file == "-") text.assign(std::istreambuf_iterator<char>(std::cin.rdbuf()), {});
    else { std::ifstream f(wide(nativePath(file)).c_str()); text.assign(std::istreambuf_iterator<char>(f), {}); }
    std::istringstream s(text);
    for (std::string l; std::getline(s, l);) {
        l = l.substr(0, l.find_first_of(";#"));
        const size_t eq = l.find('=');
        if (eq == std::string::npos) continue;
        const auto trim = [](std::string x) { const size_t b = x.find_first_not_of(" \t\r\""), e = x.find_last_not_of(" \t\r\""); return b == std::string::npos ? std::string() : x.substr(b, e - b + 1); };
        c[trim(l.substr(0, eq))] = trim(l.substr(eq + 1));
    }
    return c;
}

int cava(const Args &a)
{
    auto c = readConfig(a);
    const auto num = [&](const char *k, double d) { return c.count(k) && !c[k].empty() ? atof(c[k].c_str()) : d; };
    const int bars = std::max(1, int(num("bars", 10))), fps = std::max(1, int(num("framerate", 60))), range = int(num("ascii_max_range", 1000));
    double noise = num("noise_reduction", 77);
    if (noise > 1) noise /= 100;
    const double mon = num("monstercat", 0);
    const bool autosens = num("autosens", 1) != 0;
    const char bar = char(int(num("bar_delimiter", ';'))), frame = char(int(num("frame_delimiter", '\n')));
    const int low = int(num("lower_cutoff_freq", 50)), high = int(num("higher_cutoff_freq", 10000));
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    IMMDeviceEnumerator *en = nullptr;
    CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en));
    IAudioClient *client = nullptr; IAudioCaptureClient *cap = nullptr; WAVEFORMATEX *fmt = nullptr;
    std::wstring device;
    Core *core = nullptr;
    int rate = 0, channels = 2, bits = 32; bool isFloat = true;
    ULONGLONG checked = 0;
    const auto current = [&](IMMDevice **d) -> std::wstring {
        std::wstring id; PWSTR s = nullptr;
        if (en && SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eConsole, d)) && SUCCEEDED((*d)->GetId(&s))) { id = s; CoTaskMemFree(s); }
        return id;
    };
    const auto close = [&] { if (cap) cap->Release(); if (client) { client->Stop(); client->Release(); } if (fmt) CoTaskMemFree(fmt); cap = nullptr; client = nullptr; fmt = nullptr; };
    const auto open = [&] {
        IMMDevice *d = nullptr;
        device = current(&d);
        if (!d) return;
        if (SUCCEEDED(d->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void **>(&client))) && SUCCEEDED(client->GetMixFormat(&fmt))
            && SUCCEEDED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, 2000000, 0, fmt, nullptr)) && SUCCEEDED(client->GetService(__uuidof(IAudioCaptureClient), reinterpret_cast<void **>(&cap)))) {
            channels = fmt->nChannels; bits = fmt->wBitsPerSample;
            isFloat = fmt->wFormatTag == WAVE_FORMAT_IEEE_FLOAT || (fmt->wFormatTag == WAVE_FORMAT_EXTENSIBLE && reinterpret_cast<WAVEFORMATEXTENSIBLE *>(fmt)->SubFormat.Data1 == WAVE_FORMAT_IEEE_FLOAT);
            if (int(fmt->nSamplesPerSec) != rate) { rate = int(fmt->nSamplesPerSec); delete core; core = new Core(bars, rate, noise, autosens, low, std::min(high, rate / 2)); }
            client->Start();
        } else close();
        d->Release();
    };
    open();
    if (!core) { rate = 48000; core = new Core(bars, rate, noise, autosens, low, high); }

    LARGE_INTEGER freq, t0, t;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);
    timeBeginPeriod(1);
    std::string line;
    for (long long n = 1;; ++n) {
        std::vector<double> fresh;
        if (cap) {
            UINT32 size = 0; HRESULT hr;
            while (SUCCEEDED(hr = cap->GetNextPacketSize(&size)) && size) {
                BYTE *d = nullptr; UINT32 got = 0; DWORD flags = 0;
                if (FAILED(cap->GetBuffer(&d, &got, &flags, nullptr, nullptr))) break;
                for (UINT32 i = 0; i < got; ++i) {
                    double v = 0;
                    if (!(flags & AUDCLNT_BUFFERFLAGS_SILENT))
                        for (int ch = 0; ch < std::min(channels, 2); ++ch) {
                            const BYTE *p = d + (size_t(i) * channels + ch) * (bits / 8);
                            v += isFloat ? double(*reinterpret_cast<const float *>(p)) * 32767 : bits == 16 ? double(*reinterpret_cast<const short *>(p)) : bits == 32 ? *reinterpret_cast<const int *>(p) / 65536.0 : ((p[0] << 8 | p[1] << 16 | p[2] << 24) >> 16);
                        }
                    fresh.push_back(v / std::min(channels, 2));
                }
                cap->ReleaseBuffer(got);
            }
            if (hr == AUDCLNT_E_DEVICE_INVALIDATED) { close(); }
        }
        // Loopback says nothing at all while nothing plays: that's silence.
        if (fresh.empty()) fresh.assign(size_t(rate / fps), 0);
        if (GetTickCount64() - checked > 1500) { // headphones in: follow them
            checked = GetTickCount64();
            IMMDevice *d = nullptr;
            const std::wstring id = current(&d);
            if (d) d->Release();
            if (id != device || !cap) { close(); open(); }
        }
        std::vector<double> v = core->run(fresh);
        for (double &x : v) x *= range;
        if (mon > 0) // monstercat's smoothing: every bar holds its neighbours up
            for (size_t z = 0; z < v.size(); ++z)
                for (size_t m = 0; m < v.size(); ++m)
                    if (m != z) v[m] = std::max(v[z] / pow(mon * 1.5, std::abs(double(z) - double(m))), v[m]);
        line.clear();
        for (double x : v) { line += std::to_string(std::min(range, std::max(0, int(x)))); line += bar; }
        line += frame;
        if (fwrite(line.data(), 1, line.size(), stdout) != line.size() || fflush(stdout)) return 0; // the shell is gone
        QueryPerformanceCounter(&t);
        const double due = double(n) / fps, now = double(t.QuadPart - t0.QuadPart) / double(freq.QuadPart);
        if (due > now) Sleep(DWORD((due - now) * 1000));
        else if (now - due > 0.5) { t0 = t; n = 0; }
    }
}
