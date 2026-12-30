#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "Hotkey.hpp"

#include <windows.h>

#include <optional>
#include <string_view>

namespace {
    using Kind = Stroke::Kind;

    // Codes from Geode's enumKeyCodes that are not Windows key codes.
    constexpr int GEODE_NUM_ENTER = 0x1009;
    constexpr int GEODE_MOUSE_4 = 0x1100;
    constexpr int GEODE_MOUSE_5 = 0x1101;

    // Bits of geode::KeyboardModifier.
    constexpr uint8_t MOD_BIT_SHIFT = 1, MOD_BIT_CONTROL = 2, MOD_BIT_ALT = 4, MOD_BIT_SUPER = 8;

    constexpr Stroke SHIFT{ Kind::Scan, 0x2A }, CONTROL{ Kind::Scan, 0x1D }, ALT{ Kind::Scan, 0x38 }, SUPER{ Kind::ScanExtended, 0x5B };

    std::optional<Stroke> findStroke(int key) {
        // Letters and digits by row; the first one has the given scan code.
        struct Row { std::string_view keys; uint16_t first; };
        for (auto [keys, first] : { Row{ "1234567890", 0x02 }, Row{ "QWERTYUIOP", 0x10 }, Row{ "ASDFGHJKL", 0x1E }, Row{ "ZXCVBNM", 0x2C } }) {
            if (key <= 0 || key > 'Z') break;
            auto index = keys.find(static_cast<char>(key));
            if (index != std::string_view::npos) return Stroke{ Kind::Scan, static_cast<uint16_t>(first + index) };
        }
        auto scan = [](int code) { return Stroke{ Kind::Scan, static_cast<uint16_t>(code) }; };
        auto extended = [](int code) { return Stroke{ Kind::ScanExtended, static_cast<uint16_t>(code) }; };

        if (key >= VK_F1 && key <= VK_F10) return scan(0x3B + key - VK_F1);
        if (key >= VK_F13 && key <= VK_F23) return scan(0x64 + key - VK_F13);

        switch (key) {
            case VK_F11: return scan(0x57);
            case VK_F12: return scan(0x58);
            case VK_F24: return scan(0x76);

            case VK_ESCAPE: return scan(0x01);
            case VK_BACK: return scan(0x0E);
            case VK_TAB: return scan(0x0F);
            case VK_RETURN: return scan(0x1C);
            case VK_SPACE: return scan(0x39);

            case VK_OEM_MINUS: return scan(0x0C);
            case VK_OEM_PLUS: return scan(0x0D);
            case VK_OEM_4: return scan(0x1A);
            case VK_OEM_6: return scan(0x1B);
            case VK_OEM_1: return scan(0x27);
            case VK_OEM_7: return scan(0x28);
            case VK_OEM_3: return scan(0x29);
            case VK_OEM_5: return scan(0x2B);
            case VK_OEM_COMMA: return scan(0x33);
            case VK_OEM_PERIOD: return scan(0x34);
            case VK_OEM_2: return scan(0x35);
            case VK_OEM_102: return scan(0x56);
            case 0xC1: return scan(0x73); // extra keys on Brazilian keyboards
            case 0xC2: return scan(0x7E);

            case VK_NUMPAD7: return scan(0x47);
            case VK_NUMPAD8: return scan(0x48);
            case VK_NUMPAD9: return scan(0x49);
            case VK_NUMPAD4: return scan(0x4B);
            case VK_NUMPAD5: return scan(0x4C);
            case VK_NUMPAD6: return scan(0x4D);
            case VK_NUMPAD1: return scan(0x4F);
            case VK_NUMPAD2: return scan(0x50);
            case VK_NUMPAD3: return scan(0x51);
            case VK_NUMPAD0: return scan(0x52);
            case VK_DECIMAL: return scan(0x53);
            case VK_MULTIPLY: return scan(0x37);
            case VK_SUBTRACT: return scan(0x4A);
            case VK_ADD: return scan(0x4E);
            case VK_DIVIDE: return extended(0x35);
            case GEODE_NUM_ENTER: return extended(0x1C);

            case VK_HOME: return extended(0x47);
            case VK_UP: return extended(0x48);
            case VK_PRIOR: return extended(0x49);
            case VK_LEFT: return extended(0x4B);
            case VK_RIGHT: return extended(0x4D);
            case VK_END: return extended(0x4F);
            case VK_DOWN: return extended(0x50);
            case VK_NEXT: return extended(0x51);
            case VK_INSERT: return extended(0x52);
            case VK_DELETE: return extended(0x53);

            case VK_LSHIFT: return SHIFT;
            case VK_RSHIFT: return scan(0x36);
            case VK_LCONTROL: return CONTROL;
            case VK_RCONTROL: return extended(0x1D);
            case VK_LMENU: return ALT;
            case VK_RMENU: return extended(0x38);
            case VK_LWIN: return SUPER;
            case VK_RWIN: return extended(0x5C);
            case VK_APPS: return extended(0x5D);

            // Their scan codes depend on the layout or on what else is held down.
            case VK_PAUSE: case VK_SNAPSHOT: case VK_NUMLOCK: case VK_SCROLL: case VK_CAPITAL: case VK_OEM_8:
                return Stroke{ Kind::VirtualKey, static_cast<uint16_t>(key) };

            case GEODE_MOUSE_4: return Stroke{ Kind::MouseButton, XBUTTON1 };
            case GEODE_MOUSE_5: return Stroke{ Kind::MouseButton, XBUTTON2 };
            default: return std::nullopt;
        }
    }

    INPUT makeInput(Stroke const& stroke, bool down) {
        INPUT input{};
        if (stroke.kind == Kind::MouseButton) {
            input.type = INPUT_MOUSE;
            input.mi.mouseData = stroke.code;
            input.mi.dwFlags = down ? MOUSEEVENTF_XDOWN : MOUSEEVENTF_XUP;
            return input;
        }
        input.type = INPUT_KEYBOARD;
        input.ki.dwFlags = down ? 0 : KEYEVENTF_KEYUP;
        if (stroke.kind == Kind::VirtualKey) {
            input.ki.wVk = stroke.code;
            input.ki.wScan = static_cast<WORD>(MapVirtualKeyW(stroke.code, MAPVK_VK_TO_VSC));
            return input;
        }
        input.ki.wScan = stroke.code;
        input.ki.dwFlags |= KEYEVENTF_SCANCODE;
        if (stroke.kind == Kind::ScanExtended) input.ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
        return input;
    }
}

Hotkey makeHotkey(int key, uint8_t modifiers) {
    auto stroke = findStroke(key);
    if (!stroke) return {};

    // A modifier key on its own also reports itself as a held modifier.
    if (key == VK_LSHIFT || key == VK_RSHIFT) modifiers &= ~MOD_BIT_SHIFT;
    if (key == VK_LCONTROL || key == VK_RCONTROL) modifiers &= ~MOD_BIT_CONTROL;
    if (key == VK_LMENU || key == VK_RMENU) modifiers &= ~MOD_BIT_ALT;
    if (key == VK_LWIN || key == VK_RWIN) modifiers &= ~MOD_BIT_SUPER;

    Hotkey hotkey;
    if (modifiers & MOD_BIT_CONTROL) hotkey.push_back(CONTROL);
    if (modifiers & MOD_BIT_SHIFT) hotkey.push_back(SHIFT);
    if (modifiers & MOD_BIT_ALT) hotkey.push_back(ALT);
    if (modifiers & MOD_BIT_SUPER) hotkey.push_back(SUPER);
    hotkey.push_back(*stroke);
    return hotkey;
}

void pressHotkey(Hotkey const& hotkey) {
    if (hotkey.empty()) return;
    std::vector<INPUT> down, up;
    for (auto& stroke : hotkey) {
        down.push_back(makeInput(stroke, true));
        up.insert(up.begin(), makeInput(stroke, false));
    }
    SendInput(static_cast<UINT>(down.size()), down.data(), sizeof(INPUT));
    Sleep(50); // long enough for Discord to notice
    SendInput(static_cast<UINT>(up.size()), up.data(), sizeof(INPUT));
    Sleep(50);
}
