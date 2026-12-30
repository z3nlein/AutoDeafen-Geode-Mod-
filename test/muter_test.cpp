// Tests AudioMuter against real Windows audio sessions. Only silent helper
// processes started here are muted; every app already running is an exception.
#include "../src/AudioMuter.hpp"

#include <windows.h>
#include <audioclient.h>
#include <audiopolicy.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>

#include <cstdio>
#include <map>
#include <vector>

using Microsoft::WRL::ComPtr;
namespace fs = std::filesystem;

static int g_failed = 0;
static void check(bool ok, char const* what) {
    std::printf("%s  %s\n", ok ? "OK    " : "FAILED", what);
    if (!ok) g_failed++;
}

static int playSilence() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ComPtr<IMMDeviceEnumerator> e; ComPtr<IMMDevice> d; ComPtr<IAudioClient> c; ComPtr<IAudioRenderClient> r;
    WAVEFORMATEX* f = nullptr; UINT32 size = 0;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&e)))) return 2;
    if (FAILED(e->GetDefaultAudioEndpoint(eRender, eConsole, &d))) return 3;
    if (FAILED(d->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &c))) return 4;
    c->GetMixFormat(&f);
    if (FAILED(c->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, 2000000, 0, f, nullptr))) return 5;
    c->GetBufferSize(&size); c->GetService(IID_PPV_ARGS(&r)); c->Start();
    for (;;) {
        UINT32 used = 0; BYTE* data = nullptr;
        c->GetCurrentPadding(&used);
        if (size > used && SUCCEEDED(r->GetBuffer(size - used, &data))) r->ReleaseBuffer(size - used, AUDCLNT_BUFFERFLAGS_SILENT);
        Sleep(50);
    }
}

struct Info { DWORD pid; bool muted; ComPtr<ISimpleAudioVolume> volume; };
static std::vector<Info> sessions() {
    std::vector<Info> out;
    ComPtr<IMMDeviceEnumerator> e; ComPtr<IMMDeviceCollection> ds; UINT n = 0;
    CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&e));
    e->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &ds); ds->GetCount(&n);
    for (UINT i = 0; i < n; i++) {
        ComPtr<IMMDevice> d; ComPtr<IAudioSessionManager2> m; ComPtr<IAudioSessionEnumerator> se; int k = 0;
        ds->Item(i, &d);
        if (FAILED(d->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, &m)) || FAILED(m->GetSessionEnumerator(&se))) continue;
        se->GetCount(&k);
        for (int j = 0; j < k; j++) {
            ComPtr<IAudioSessionControl> c; ComPtr<IAudioSessionControl2> c2; Info info{};
            if (FAILED(se->GetSession(j, &c)) || FAILED(c.As(&c2)) || FAILED(c.As(&info.volume))) continue;
            BOOL b = FALSE; info.volume->GetMute(&b); info.muted = b; c2->GetProcessId(&info.pid);
            out.push_back(info);
        }
    }
    return out;
}

// -1: no session, 0: audible, 1: muted
static int state(DWORD pid) {
    for (auto& s : sessions()) if (s.pid == pid) return s.muted;
    return -1;
}
static bool waitFor(DWORD pid, int want, int ms = 4000) {
    for (int t = 0; t < ms; t += 50) { if (state(pid) == want) return true; Sleep(50); }
    return false;
}
static void setMute(DWORD pid, bool m) { for (auto& s : sessions()) if (s.pid == pid) s.volume->SetMute(m, nullptr); }

static PROCESS_INFORMATION start(fs::path const& exe, std::wstring const& args) {
    std::wstring cmd = L"\"" + exe.wstring() + L"\" " + args;
    STARTUPINFOW si{ sizeof(si) }; PROCESS_INFORMATION pi{};
    CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi);
    return pi;
}
static void stop(PROCESS_INFORMATION& p) { TerminateProcess(p.hProcess, 0); WaitForSingleObject(p.hProcess, 5000); }

static std::wstring nameOf(DWORD pid) {
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    wchar_t p[4096]; DWORD n = 4096; bool ok = h && QueryFullProcessImageNameW(h, 0, p, &n);
    if (h) CloseHandle(h);
    if (!ok) return L"";
    std::wstring s = fs::path(std::wstring(p, n)).filename().wstring();
    CharLowerBuffW(s.data(), (DWORD)s.size());
    return s;
}

int wmain(int argc, wchar_t** argv) {
    if (argc > 1 && std::wstring(argv[1]) == L"play") return playSilence();
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    fs::path self = fs::absolute(argv[0]);
    fs::path dir = self.parent_path();
    fs::path file = dir / "test-state.txt";
    AudioMuter::Options options;
    options.systemSounds = false;
    options.exceptions.insert(L"");
    for (auto& s : sessions()) options.exceptions.insert(nameOf(s.pid));

    // Helper that mutes and then dies without cleaning up.
    if (argc > 1 && std::wstring(argv[1]) == L"crash") {
        options.exceptions.erase(L"am_a.exe");
        AudioMuter muter(file); muter.setOptions(options); muter.setMuted(true);
        Sleep(1500); TerminateProcess(GetCurrentProcess(), 1);
    }

    auto parsed = AudioMuter::parseExceptions(" Discord.exe, spotify ,,");
    check(parsed.size() == 2 && parsed.contains(L"discord.exe") && parsed.contains(L"spotify.exe"), "Exception list is parsed correctly");

    std::error_code ec; fs::remove(file, ec);
    fs::path exe[4];
    for (int i = 0; i < 4; i++) {
        exe[i] = dir / (std::wstring(L"am_") + wchar_t(L'a' + i) + L".exe");
        fs::copy_file(self, exe[i], fs::copy_options::overwrite_existing);
    }
    std::map<DWORD, bool> before;
    for (auto& s : sessions()) before[s.pid] = s.muted;

    auto a = start(exe[0], L"play");
    auto b = start(exe[1], L"play"); // muted by the user
    auto c = start(exe[2], L"play"); // on the exception list
    options.exceptions.insert(L"am_c.exe");
    options.exceptions.erase(L"hasteclip.exe"); // has to be left alone without being listed
    fs::path recorder = dir / "hasteclip.exe";
    fs::copy_file(self, recorder, fs::copy_options::overwrite_existing);
    auto r = start(recorder, L"play");
    check(waitFor(r.dwProcessId, 0), "Clip program has an audio session");
    if (!waitFor(a.dwProcessId, 0) || !waitFor(b.dwProcessId, 0) || !waitFor(c.dwProcessId, 0)) {
        check(false, "Test programs have audio sessions"); stop(a); stop(b); stop(c); return 1;
    }
    setMute(b.dwProcessId, true);
    {
        AudioMuter muter(file);
        muter.setOptions(options);
        auto t0 = GetTickCount64();
        muter.setMuted(true);
        check(waitFor(a.dwProcessId, 1), "Other program gets muted");
        std::printf("        after %llu ms\n", GetTickCount64() - t0);
        check(state(c.dwProcessId) == 0, "Exception stays audible");
        check(state(r.dwProcessId) == 0, "HasteClip is not muted");
        stop(r);

        auto d = start(exe[3], L"play");
        check(waitFor(d.dwProcessId, 1), "Program started later gets muted too");

        bool same = true;
        for (auto& s : sessions()) if (before.contains(s.pid) && before[s.pid] != s.muted) same = false;
        check(same, "Programs already running (exceptions) are unchanged");

        stop(d); // closed while muted
        muter.setMuted(false);
        check(waitFor(a.dwProcessId, 0), "Sound comes back");
        Sleep(300);
        check(state(b.dwProcessId) == 1, "Program muted by the user stays muted");
        d = start(exe[3], L"play");
        check(waitFor(d.dwProcessId, 0, 8000), "Program closed while muted has sound again after a restart");
        stop(d);

        muter.setMuted(true);
        check(waitFor(a.dwProcessId, 1), "Muted a second time");
        muter.shutdown();
        check(state(a.dwProcessId) == 0, "Shutting down restores the sound");
    }
    auto crash = start(self, L"crash");
    check(waitFor(a.dwProcessId, 1), "Muted before the crash");
    WaitForSingleObject(crash.hProcess, 8000);
    check(state(a.dwProcessId) == 1 && fs::exists(file), "Still muted after the crash, but remembered");
    {
        AudioMuter muter(file);
        check(waitFor(a.dwProcessId, 0), "Next start repairs the sound");
        Sleep(200);
        // Program d was closed right around a mute, so it may still be listed.
        // It has to come back audible, and then nothing may be left over.
        std::string left;
        if (FILE* in = _wfopen(file.c_str(), L"rb")) {
            char buffer[8192]; left.assign(buffer, fread(buffer, 1, sizeof(buffer), in)); fclose(in);
        }
        check(left.find("am_a.exe") == std::string::npos, "Repaired program is gone from the state file");
        std::printf("        pending: %s\n", left.empty() ? "nothing" : left.substr(left.find_last_of('\\') + 1, 8).c_str());
        auto d = start(exe[3], L"play");
        check(waitFor(d.dwProcessId, 0, 8000), "Program d has sound again");
        for (int i = 0; i < 80 && fs::exists(file); i++) Sleep(100);
        check(!fs::exists(file), "State file is cleaned up afterwards");
        check(state(d.dwProcessId) == 0, "Program d stays audible");
        stop(d);
    }
    setMute(b.dwProcessId, false);
    stop(a); stop(b); stop(c);
    std::printf("\n%d failed\n", g_failed);
    return g_failed != 0;
}
