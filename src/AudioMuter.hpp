#pragma once

#include <condition_variable>
#include <filesystem>
#include <mutex>
#include <set>
#include <string>
#include <thread>

#include "Hotkey.hpp"

// Mutes the audio sessions of every other process through the Windows volume
// mixer, and later unmutes exactly the ones it muted. All COM work happens on a
// worker thread so the game never stutters.
class AudioMuter {
public:
    struct Options {
        std::set<std::wstring> exceptions; // lower-case exe names
        bool systemSounds = true;
        // Muting Discord in the volume mixer also silences the game sound it
        // records for a stream. If this is set, Discord is deafened with that
        // hotkey instead and its volume is left alone.
        Hotkey deafenKey;
    };

    // stateFile remembers what is muted, so a crash cannot leave apps silent.
    explicit AudioMuter(std::filesystem::path stateFile);
    ~AudioMuter();

    AudioMuter(AudioMuter const&) = delete;
    AudioMuter& operator=(AudioMuter const&) = delete;

    void setOptions(Options options);
    void setMuted(bool muted);

    // Unmutes everything and ends the worker thread.
    void shutdown();

    static std::set<std::wstring> parseExceptions(std::string const& list);

private:
    void run();

    std::filesystem::path m_stateFile;
    std::mutex m_mutex;
    std::condition_variable m_wake;
    Options m_options;
    bool m_wantMuted = false;
    bool m_stop = false;
    bool m_changed = false;
    std::thread m_thread;
};
