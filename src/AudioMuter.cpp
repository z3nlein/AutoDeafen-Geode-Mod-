#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "AudioMuter.hpp"

#include <windows.h>
#include <audiopolicy.h>
#include <mmdeviceapi.h>
#include <tlhelp32.h>
#include <wrl/client.h>

#include <chrono>
#include <fstream>
#include <map>
#include <utility>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace {
    // How often to look for programs that start playing while muted.
    constexpr auto RESCAN_MUTED = std::chrono::milliseconds(300);
    // How often to look for programs that still have to be unmuted.
    constexpr auto RESCAN_PENDING = std::chrono::seconds(3);

    struct Session {
        std::wstring instanceId; // one running session
        std::wstring appId;      // stays the same when the app restarts
        DWORD pid = 0;
        bool system = false;
        ComPtr<ISimpleAudioVolume> volume;
        ComPtr<IAudioSessionControl2> control;
    };

    std::wstring lower(std::wstring text) {
        if (!text.empty()) CharLowerBuffW(text.data(), static_cast<DWORD>(text.size()));
        return text;
    }

    std::wstring widen(std::string const& text) {
        int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
        std::wstring out(size, L'\0');
        MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), size);
        return out;
    }

    std::string narrow(std::wstring const& text) {
        int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
        std::string out(size, '\0');
        WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), size, nullptr, nullptr);
        return out;
    }

    std::wstring processName(DWORD pid) {
        HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!process) return {};
        wchar_t path[32768];
        DWORD size = static_cast<DWORD>(std::size(path));
        bool ok = QueryFullProcessImageNameW(process, 0, path, &size);
        CloseHandle(process);
        if (!ok) return {};
        std::wstring full(path, size);
        return lower(full.substr(full.find_last_of(L'\\') + 1));
    }

    std::wstring takeString(LPWSTR text) {
        std::wstring out = text ? text : L"";
        CoTaskMemFree(text);
        return out;
    }

    bool isDiscord(std::wstring const& name) {
        return name == L"discord.exe" || name == L"discordptb.exe" || name == L"discordcanary.exe";
    }

    // Programs that only record. Muting them would silence the game in their clips.
    bool isRecorder(std::wstring const& name) {
        return name == L"hasteclip.exe";
    }

    // Whether a Discord is running that the user did not list as an exception.
    bool shouldDeafen(AudioMuter::Options const& options) {
        if (options.deafenKey.empty()) return false;
        HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snapshot == INVALID_HANDLE_VALUE) return false;
        PROCESSENTRY32W entry{};
        entry.dwSize = sizeof(entry);
        bool found = false;
        for (BOOL ok = Process32FirstW(snapshot, &entry); ok && !found; ok = Process32NextW(snapshot, &entry)) {
            std::wstring name = lower(entry.szExeFile);
            found = isDiscord(name) && !options.exceptions.contains(name);
        }
        CloseHandle(snapshot);
        return found;
    }

    // All sessions on all active output devices, not only the default one.
    std::vector<Session> listSessions() {
        std::vector<Session> out;
        ComPtr<IMMDeviceEnumerator> enumerator;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator)))) return out;
        ComPtr<IMMDeviceCollection> devices;
        if (FAILED(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &devices))) return out;
        UINT deviceCount = 0;
        devices->GetCount(&deviceCount);

        for (UINT d = 0; d < deviceCount; d++) {
            ComPtr<IMMDevice> device;
            ComPtr<IAudioSessionManager2> manager;
            ComPtr<IAudioSessionEnumerator> sessions;
            if (FAILED(devices->Item(d, &device))) continue;
            if (FAILED(device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, &manager))) continue;
            if (FAILED(manager->GetSessionEnumerator(&sessions))) continue;
            int sessionCount = 0;
            sessions->GetCount(&sessionCount);

            for (int s = 0; s < sessionCount; s++) {
                ComPtr<IAudioSessionControl> control;
                Session session;
                if (FAILED(sessions->GetSession(s, &control))) continue;
                if (FAILED(control.As(&session.control))) continue;
                if (FAILED(control.As(&session.volume))) continue;

                LPWSTR text = nullptr;
                if (FAILED(session.control->GetSessionInstanceIdentifier(&text))) continue;
                session.instanceId = takeString(text);
                text = nullptr;
                if (FAILED(session.control->GetSessionIdentifier(&text))) continue;
                session.appId = takeString(text);

                session.control->GetProcessId(&session.pid);
                session.system = session.control->IsSystemSoundsSession() == S_OK;
                out.push_back(std::move(session));
            }
        }
        return out;
    }

    // Only ever touched by the worker thread.
    class Worker {
    public:
        explicit Worker(std::filesystem::path file) : m_file(std::move(file)) {
            std::ifstream in(m_file, std::ios::binary);
            for (std::string line; std::getline(in, line);) {
                if (!line.empty()) m_pending.insert(widen(line));
            }
        }

        bool hasPending() const { return !m_pending.empty(); }

        void mute(AudioMuter::Options const& options) {
            bool added = false;
            std::vector<Session> targets;
            for (auto& session : listSessions()) {
                if (m_seen.contains(session.instanceId)) continue;
                if (session.pid == GetCurrentProcessId()) continue;
                // Windows still lists sessions of closed programs for a while.
                AudioSessionState state = AudioSessionStateExpired;
                session.control->GetState(&state);
                if (state == AudioSessionStateExpired) continue;
                if (session.system) {
                    if (!options.systemSounds) continue;
                }
                else {
                    std::wstring name = processName(session.pid);
                    if (options.exceptions.contains(name) || isRecorder(name)) continue;
                    if (!options.deafenKey.empty() && isDiscord(name)) continue;
                }

                m_seen.insert(session.instanceId);
                BOOL alreadyMuted = FALSE;
                session.volume->GetMute(&alreadyMuted);
                // Windows hands our mute on to new sessions of the same app.
                // Any other muted session was muted by the user: leave it alone.
                if (alreadyMuted && !m_mutedApps.contains(session.appId) && !m_pending.contains(session.appId)) continue;

                added |= m_mutedApps.insert(session.appId).second;
                targets.push_back(std::move(session));
            }
            // Write first, so that a crash in between can still be repaired.
            if (added) save();
            for (auto& session : targets) {
                session.volume->SetMute(TRUE, nullptr);
                m_muted.push_back(std::move(session));
            }
        }

        // The hotkey is a toggle, so remember whether it was pressed, and which.
        void deafen(AudioMuter::Options const& options) {
            if (!m_deafenedWith.empty() || !shouldDeafen(options)) return;
            pressHotkey(options.deafenKey);
            m_deafenedWith = options.deafenKey;
        }

        void unmute() {
            m_pending.insert(m_mutedApps.begin(), m_mutedApps.end());
            for (auto& session : m_muted) session.volume->SetMute(FALSE, nullptr);
            m_muted.clear();
            m_mutedApps.clear();
            m_seen.clear();
            restorePending();
            if (!m_deafenedWith.empty()) {
                pressHotkey(m_deafenedWith);
                m_deafenedWith.clear();
            }
        }

        // An app that was closed while muted would come back muted, so it stays
        // on the list until it has been seen again.
        void restorePending() {
            if (m_pending.empty()) return;
            std::set<std::wstring> restored;
            for (auto& session : listSessions()) {
                if (!m_pending.contains(session.appId)) continue;
                AudioSessionState state = AudioSessionStateExpired;
                session.control->GetState(&state);
                if (SUCCEEDED(session.volume->SetMute(FALSE, nullptr)) && state != AudioSessionStateExpired) {
                    restored.insert(session.appId);
                }
            }
            if (restored.empty()) {
                save();
                return;
            }
            for (auto& id : restored) m_pending.erase(id);
            save();
        }

    private:
        void save() {
            std::set<std::wstring> all = m_pending;
            all.insert(m_mutedApps.begin(), m_mutedApps.end());
            std::error_code error;
            if (all.empty()) {
                std::filesystem::remove(m_file, error);
                return;
            }
            std::filesystem::create_directories(m_file.parent_path(), error);
            std::ofstream out(m_file, std::ios::binary | std::ios::trunc);
            for (auto& id : all) out << narrow(id) << '\n';
        }

        std::filesystem::path m_file;
        std::vector<Session> m_muted;
        std::set<std::wstring> m_mutedApps;
        std::set<std::wstring> m_seen;
        std::set<std::wstring> m_pending;
        Hotkey m_deafenedWith;
    };
}

AudioMuter::AudioMuter(std::filesystem::path stateFile)
    : m_stateFile(std::move(stateFile)), m_thread([this] { run(); }) {}

AudioMuter::~AudioMuter() {
    shutdown();
}

void AudioMuter::setOptions(Options options) {
    std::lock_guard lock(m_mutex);
    m_options = std::move(options);
}

void AudioMuter::setMuted(bool muted) {
    {
        std::lock_guard lock(m_mutex);
        if (m_wantMuted == muted) return;
        m_wantMuted = muted;
        m_changed = true;
    }
    m_wake.notify_one();
}

void AudioMuter::shutdown() {
    {
        std::lock_guard lock(m_mutex);
        m_stop = true;
    }
    m_wake.notify_one();
    if (m_thread.joinable()) m_thread.join();
}

void AudioMuter::run() {
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return;
    {
        Worker worker(m_stateFile);
        worker.restorePending();
        bool muted = false;

        std::unique_lock lock(m_mutex);
        while (!m_stop) {
            auto ready = [this] { return m_stop || m_changed; };
            if (muted) m_wake.wait_for(lock, RESCAN_MUTED, ready);
            else if (worker.hasPending()) m_wake.wait_for(lock, RESCAN_PENDING, ready);
            else m_wake.wait(lock, ready);
            if (m_stop) break;

            m_changed = false;
            bool want = m_wantMuted;
            Options options = m_options;
            lock.unlock();

            if (want) {
                worker.mute(options);
                if (!muted) worker.deafen(options);
            }
            else if (muted) worker.unmute();
            else worker.restorePending();
            muted = want;

            lock.lock();
        }
        lock.unlock();
        if (muted) worker.unmute();
    }
    CoUninitialize();
}

std::set<std::wstring> AudioMuter::parseExceptions(std::string const& list) {
    std::set<std::wstring> out;
    std::wstring text = lower(widen(list));
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find(L',', start);
        if (end == std::wstring::npos) end = text.size();
        std::wstring name = text.substr(start, end - start);
        size_t first = name.find_first_not_of(L" \t");
        if (first != std::wstring::npos) {
            name = name.substr(first, name.find_last_not_of(L" \t") - first + 1);
            if (!name.ends_with(L".exe")) name += L".exe";
            out.insert(name);
        }
        start = end + 1;
    }
    return out;
}
