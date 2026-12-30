#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>

#include <cstdlib>
#include <filesystem>

#include "AudioMuter.hpp"

using namespace geode::prelude;

namespace {
    struct Settings {
        bool enabled = true;
        double percent = 50.0;
        bool unmuteOnPause = true;
        bool practice = false;
        bool testmode = false;
    };

    Settings s_settings;
    // Never deleted: joining a thread while the DLL unloads could hang the game.
    // The Exiting event below does the cleanup instead.
    AudioMuter* s_muter = nullptr;

    void setMuted(bool muted) {
        if (s_muter) s_muter->setMuted(muted);
    }

    void loadSettings() {
        auto mod = Mod::get();
        s_settings.enabled = mod->getSettingValue<bool>("enabled");
        s_settings.percent = mod->getSettingValue<double>("percent");
        s_settings.unmuteOnPause = mod->getSettingValue<bool>("unmute-on-pause");
        s_settings.practice = mod->getSettingValue<bool>("practice");
        s_settings.testmode = mod->getSettingValue<bool>("testmode");

        AudioMuter::Options options;
        options.systemSounds = mod->getSettingValue<bool>("system-sounds");
        options.exceptions = AudioMuter::parseExceptions(mod->getSettingValue<std::string>("exceptions"));
        if (mod->getSettingValue<bool>("discord-stream")) {
            // The setting allows several keys; the first one that can be pressed counts.
            for (auto& bind : mod->getSettingValue<std::vector<Keybind>>("deafen-keybind")) {
                options.deafenKey = makeHotkey(static_cast<int>(bind.key), bind.modifiers.value);
                if (!options.deafenKey.empty()) break;
            }
            if (options.deafenKey.empty()) log::warn("No usable deafen key set, Discord is muted in the mixer instead");
        }
        if (s_muter) s_muter->setOptions(std::move(options));

        if (!s_settings.enabled) setMuted(false);
    }

    // Up to 1.1.1 the key was a list of F1 to F12 saved as text. Keep that choice.
    void migrateDeafenKey() {
        auto mod = Mod::get();
        auto& saved = mod->getSavedSettingsData();
        if (!saved.contains("deafen-key")) return;
        if (!saved.contains("deafen-keybind")) {
            if (auto bind = Keybind::fromString(saved["deafen-key"].asString().unwrapOr(""))) {
                auto setting = typeinfo_pointer_cast<KeybindSettingV3>(mod->getSetting("deafen-keybind"));
                if (setting) setting->setValue({ bind.unwrap() });
            }
        }
        saved.erase("deafen-key");
    }

    std::filesystem::path stateFile() {
        wchar_t* appData = nullptr;
        size_t size = 0;
        _wdupenv_s(&appData, &size, L"LOCALAPPDATA");
        std::filesystem::path base = appData ? appData : L".";
        std::free(appData);
        return base / L"GeometryDash" / L"automute-state.txt";
    }
}

$on_mod(Loaded) {
    migrateDeafenKey();
    s_muter = new AudioMuter(stateFile());
    loadSettings();
    for (auto key : { "enabled", "unmute-on-pause", "practice", "testmode", "system-sounds", "discord-stream" }) {
        listenForSettingChanges<bool>(key, [](bool) { loadSettings(); });
    }
    listenForSettingChanges<double>("percent", [](double) { loadSettings(); });
    listenForSettingChanges<std::string>("exceptions", [](std::string) { loadSettings(); });
    listenForSettingChanges<std::vector<Keybind>>("deafen-keybind", [](std::vector<Keybind>) { loadSettings(); });
}

$on_game(Exiting) {
    if (s_muter) s_muter->shutdown();
}

class $modify(AutoMutePlayLayer, PlayLayer) {
    bool shouldMute() {
        if (!s_settings.enabled || !m_started || !m_player1) return false;
        if (m_player1->m_isDead || m_hasCompletedLevel) return false;
        if (m_isPlatformer) return false; // no percentage there
        if (m_isPracticeMode && !s_settings.practice) return false;
        if (m_isTestMode && !s_settings.testmode) return false;
        return this->getCurrentPercent() >= s_settings.percent;
    }

    void postUpdate(float dt) {
        PlayLayer::postUpdate(dt);
        setMuted(this->shouldMute());
    }

    void destroyPlayer(PlayerObject* player, GameObject* object) {
        PlayLayer::destroyPlayer(player, object);
        // Noclip and the anti-cheat spike get here without a real death.
        if (m_player1 && m_player1->m_isDead) setMuted(false);
    }

    void levelComplete() {
        PlayLayer::levelComplete();
        setMuted(false);
    }

    void resetLevel() {
        PlayLayer::resetLevel();
        setMuted(false);
    }

    void pauseGame(bool unfocused) {
        PlayLayer::pauseGame(unfocused);
        if (s_settings.unmuteOnPause) setMuted(false);
    }

    void onQuit() {
        setMuted(false);
        PlayLayer::onQuit();
    }

    void onExit() {
        setMuted(false);
        PlayLayer::onExit();
    }
};
