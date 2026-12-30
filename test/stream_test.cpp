// Does a program that streams the game's sound (like Discord) keep capturing it
// while AudioMuter has muted that program? "Game" plays a very quiet 17 kHz tone,
// "Discord" plays silence and records the game both ways Windows offers.
#include "../src/AudioMuter.hpp"

#include <windows.h>
#include <audioclient.h>
#include <audioclientactivationparams.h>
#include <audiopolicy.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <cmath>
#include <cstdio>
#include <vector>

using namespace Microsoft::WRL;
namespace fs = std::filesystem;
constexpr double PI = 3.14159265358979, FREQ = 17000.0;

struct Shared { volatile float process, device; volatile LONG ready; };
static Shared* shared() {
    HANDLE h = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Shared), L"Local\\automute_stream_test");
    return static_cast<Shared*>(MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Shared)));
}
static ComPtr<IMMDevice> device() {
    ComPtr<IMMDeviceEnumerator> e; ComPtr<IMMDevice> d;
    CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&e));
    e->GetDefaultAudioEndpoint(eRender, eConsole, &d);
    return d;
}

struct Player {
    ComPtr<IAudioClient> c; ComPtr<IAudioRenderClient> r; WAVEFORMATEX* f = nullptr; UINT32 size = 0; double phase = 0; float amp;
    explicit Player(float a) : amp(a) {
        device()->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &c);
        c->GetMixFormat(&f); // shared mode mixes in 32 bit float
        c->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, 2000000, 0, f, nullptr);
        c->GetBufferSize(&size); c->GetService(IID_PPV_ARGS(&r)); c->Start();
    }
    void feed() {
        UINT32 used = 0; BYTE* data = nullptr; c->GetCurrentPadding(&used);
        UINT32 n = size - used;
        if (!n || FAILED(r->GetBuffer(n, &data))) return;
        auto out = reinterpret_cast<float*>(data);
        for (UINT32 i = 0; i < n; i++) {
            phase = std::fmod(phase + 2 * PI * FREQ / f->nSamplesPerSec, 2 * PI);
            for (int ch = 0; ch < f->nChannels; ch++) *out++ = amp * (float)std::sin(phase);
        }
        r->ReleaseBuffer(n, 0);
    }
};

struct Handler : RuntimeClass<RuntimeClassFlags<ClassicCom>, FtmBase, IActivateAudioInterfaceCompletionHandler> {
    HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    STDMETHODIMP ActivateCompleted(IActivateAudioInterfaceAsyncOperation*) override { SetEvent(done); return S_OK; }
};

struct Recorder {
    ComPtr<IAudioClient> c; ComPtr<IAudioCaptureClient> cap; WAVEFORMATEX f{ WAVE_FORMAT_IEEE_FLOAT, 2, 48000, 384000, 8, 32, 0 };
    HRESULT hr = S_OK; std::vector<float> buf; float level = 0;
    explicit Recorder(DWORD pid) {
        if (pid) {
            AUDIOCLIENT_ACTIVATION_PARAMS p{}; p.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
            p.ProcessLoopbackParams.TargetProcessId = pid;
            p.ProcessLoopbackParams.ProcessLoopbackMode = PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE;
            PROPVARIANT v{}; v.vt = VT_BLOB; v.blob.cbSize = sizeof(p); v.blob.pBlobData = reinterpret_cast<BYTE*>(&p);
            auto h = Make<Handler>(); ComPtr<IActivateAudioInterfaceAsyncOperation> op;
            hr = ActivateAudioInterfaceAsync(VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK, __uuidof(IAudioClient), &v, h.Get(), &op);
            if (FAILED(hr)) return;
            WaitForSingleObject(h->done, 5000);
            ComPtr<IUnknown> u; HRESULT inner = E_FAIL; op->GetActivateResult(&inner, &u); hr = inner;
            if (FAILED(hr)) return;
            u.As(&c);
        } else device()->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &c);
        hr = c->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY, 2000000, 0, &f, nullptr);
        if (SUCCEEDED(hr)) hr = c->GetService(IID_PPV_ARGS(&cap));
        if (SUCCEEDED(hr)) hr = c->Start();
    }
    void poll() {
        if (FAILED(hr)) { level = -1; return; }
        BYTE* data; UINT32 n; DWORD flags;
        while (cap->GetBuffer(&data, &n, &flags, nullptr, nullptr) == S_OK) {
            for (UINT32 i = 0; i < n; i++) buf.push_back(flags & AUDCLNT_BUFFERFLAGS_SILENT ? 0.f : reinterpret_cast<float*>(data)[i * 2]);
            cap->ReleaseBuffer(n);
        }
        while (buf.size() >= 4800) { // strength of the 17 kHz tone in 100 ms
            double re = 0, im = 0;
            for (int i = 0; i < 4800; i++) { re += buf[i] * std::cos(2 * PI * FREQ * i / 48000); im += buf[i] * std::sin(2 * PI * FREQ * i / 48000); }
            level = (float)(2 * std::sqrt(re * re + im * im) / 4800);
            buf.erase(buf.begin(), buf.begin() + 4800);
        }
    }
};

// Applies to every session of the process; returns "all muted".
static bool sessions(DWORD pid, int set, int* count) {
    ComPtr<IAudioSessionManager2> m; ComPtr<IAudioSessionEnumerator> se; int k = 0; bool all = true; *count = 0;
    device()->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, &m); m->GetSessionEnumerator(&se); se->GetCount(&k);
    for (int i = 0; i < k; i++) {
        ComPtr<IAudioSessionControl> c; ComPtr<IAudioSessionControl2> c2; ComPtr<ISimpleAudioVolume> v; DWORD p = 0; BOOL b = FALSE;
        se->GetSession(i, &c); c.As(&c2); c.As(&v); c2->GetProcessId(&p);
        if (p != pid) continue;
        if (set >= 0) v->SetMute(set, nullptr);
        v->GetMute(&b); all = all && b; ++*count;
    }
    return all && *count;
}
static PROCESS_INFORMATION start(fs::path const& exe, std::wstring const& args) {
    std::wstring cmd = L"\"" + exe.wstring() + L"\" " + args; STARTUPINFOW si{ sizeof(si) }; PROCESS_INFORMATION pi{};
    CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi); return pi;
}

int wmain(int argc, wchar_t** argv) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    std::wstring mode = argc > 1 ? argv[1] : L"";
    if (mode == L"game" || mode == L"silence") { Player p(mode == L"game" ? 0.004f : 0.f); for (;;) { p.feed(); Sleep(20); } }
    Shared* s = shared();
    if (mode == L"discord") {
        Player own(0.f); Recorder a(_wtoi(argv[2])), b(0);
        std::printf("Capture ready: game only 0x%08lx, whole device 0x%08lx\n", a.hr, b.hr); std::fflush(stdout);
        s->ready = 1;
        for (;;) { own.feed(); a.poll(); b.poll(); s->process = a.level; s->device = b.level; Sleep(20); }
    }
    fs::path self = fs::absolute(argv[0]), game = self.parent_path() / "st_game.exe", disc = self.parent_path() / "discord.exe";
    fs::copy_file(self, game, fs::copy_options::overwrite_existing); fs::copy_file(self, disc, fs::copy_options::overwrite_existing);
    fs::copy_file(self, self.parent_path() / "st_other.exe", fs::copy_options::overwrite_existing);

    // Everything already running is an exception, so nothing of the user's is muted.
    AudioMuter::Options o; o.systemSounds = false; o.exceptions = { L"", L"st_game.exe" };
    o.deafenKey = makeHotkey(VK_F24, 0); // on no keyboard, and caught here before it reaches other programs
    if (!RegisterHotKey(nullptr, 1, MOD_NOREPEAT, VK_F24)) { std::printf("F24 is already taken\n"); return 2; }
    // Waits up to 3 s for the expected presses, then a little longer for surplus ones.
    auto presses = [](int want) {
        int k = 0; ULONGLONG t0 = GetTickCount64(), end = t0 + 3000, last = 0; bool reached = want == 0;
        if (reached) end = t0 + 500;
        while (GetTickCount64() < end) {
            MSG msg;
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) if (msg.message == WM_HOTKEY) { k++; last = GetTickCount64() - t0; }
            if (!reached && k >= want) { reached = true; end = GetTickCount64() + 300; }
            Sleep(5);
        }
        bool modifier = (GetAsyncKeyState(VK_SHIFT) | GetAsyncKeyState(VK_CONTROL) | GetAsyncKeyState(VK_MENU)) & 0x8000;
        std::printf("        %d presses, last after %llu ms, Shift/Ctrl/Alt=%d\n", k, last, modifier);
        return k == want;
    };
    {
        ComPtr<IMMDeviceEnumerator> e; ComPtr<IMMDeviceCollection> ds; UINT n = 0;
        CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&e));
        e->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &ds); ds->GetCount(&n);
        for (UINT i = 0; i < n; i++) {
            ComPtr<IMMDevice> d; ComPtr<IAudioSessionManager2> m; ComPtr<IAudioSessionEnumerator> se; int k = 0;
            ds->Item(i, &d); d->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, &m); m->GetSessionEnumerator(&se); se->GetCount(&k);
            for (int j = 0; j < k; j++) {
                ComPtr<IAudioSessionControl> c; ComPtr<IAudioSessionControl2> c2; DWORD p = 0; se->GetSession(j, &c); c.As(&c2); c2->GetProcessId(&p);
                HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, p); wchar_t t[4096]; DWORD z = 4096;
                if (h && QueryFullProcessImageNameW(h, 0, t, &z)) { auto w = fs::path(std::wstring(t, z)).filename().wstring(); CharLowerBuffW(w.data(), (DWORD)w.size()); o.exceptions.insert(w); }
                if (h) CloseHandle(h);
            }
        }
    }
    o.exceptions.erase(L"discord.exe"); // a real Discord is safe too: deafenKey protects it
    auto g = start(game, L"game"), other = start(disc.parent_path() / "st_other.exe", L"silence"); Sleep(500);
    auto d = start(disc, L"discord " + std::to_wstring(g.dwProcessId));
    for (int i = 0; i < 100 && !s->ready; i++) Sleep(100);
    Sleep(1500);
    int n = 0, failed = 0;
    auto show = [&](char const* what) { std::printf("%-34s game only %.5f | whole device %.5f\n", what, s->process, s->device); };
    auto check = [&](bool ok, char const* what) { std::printf("%s  %s\n", ok ? "OK    " : "FAILED", what); failed += !ok; };
    show("Before"); check(s->process > 0.001f && s->device > 0.0001f, "Stream captures the game");
    float p0 = s->process, d0 = s->device;
    {
        AudioMuter m(self.parent_path() / "stream-state.txt"); m.setOptions(o); m.setMuted(true); Sleep(1500);
        bool muted = sessions(d.dwProcessId, -1, &n); std::printf("Discord stand-in: %d session(s)\n", n);
        check(!muted, "Discord stand-in is not muted in the mixer");
        check(sessions(other.dwProcessId, -1, &n), "Other program is muted");
        check(presses(1), "Deafen key pressed exactly once");
        show("While muted");
        check(s->process > p0 * 0.9f, "Window share: game sound unchanged");
        check(s->device > d0 * 0.9f, "Screen share: game sound unchanged");
        m.setMuted(false);
        check(presses(1), "Pressed exactly once when unmuting");
        check(!sessions(other.dwProcessId, -1, &n), "Other program has sound again");
        m.setMuted(true); Sleep(500); m.shutdown();
        check(presses(2), "Shutting down undeafens");
        o.exceptions.insert(L"discord.exe");
        AudioMuter m2(self.parent_path() / "stream-state.txt"); m2.setOptions(o); m2.setMuted(true); Sleep(500);
        check(presses(0), "Discord as an exception: no key press");
    }
    // Control: the measurement has to react when the game itself is muted.
    sessions(g.dwProcessId, 1, &n); Sleep(1000); show("Control: game itself muted");
    check(s->process < p0 * 0.1f || s->device < d0 * 0.1f, "Control check reacts");
    sessions(g.dwProcessId, 0, &n);
    TerminateProcess(d.hProcess, 0); TerminateProcess(other.hProcess, 0); TerminateProcess(g.hProcess, 0);
    std::printf("\n%d failed\n", failed); return failed != 0;
}
