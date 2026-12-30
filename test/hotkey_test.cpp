// Every key Geode can report must be pressed so that Geode would report the same
// key again. geode_keys.inc is cut out of the Geode source by CMakeLists.txt.
#include "../src/Hotkey.hpp"

#include <windows.h>

#include <array>
#include <cstdio>
#include <string>

#include "geode_keys.inc"

static int failed = 0;
static void check(bool ok, char const* what) { std::printf("%s  %s\n", ok ? "OK    " : "FAILED", what); failed += !ok; }

struct Seen { DWORD vk, scan, flags; };
static std::vector<Seen> seen;
// Records what we press and keeps it away from every other program.
static LRESULT CALLBACK hook(int code, WPARAM w, LPARAM l) {
    auto k = reinterpret_cast<KBDLLHOOKSTRUCT*>(l);
    if (code != HC_ACTION || !(k->flags & LLKHF_INJECTED)) return CallNextHookEx(nullptr, code, w, l);
    seen.push_back({ k->vkCode, k->scanCode, k->flags });
    return 1;
}
static std::vector<Seen> press(Hotkey hotkey) {
    seen.clear();
    HANDLE t = CreateThread(nullptr, 0, [](void* p) -> DWORD { pressHotkey(*static_cast<Hotkey*>(p)); return 0; }, &hotkey, 0, nullptr);
    while (MsgWaitForMultipleObjects(1, &t, FALSE, 2000, QS_ALLINPUT) == WAIT_OBJECT_0 + 1) { MSG m; while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {} }
    CloseHandle(t);
    return seen;
}

int main() {
    HKL layout = GetKeyboardLayout(GetWindowThreadProcessId(GetForegroundWindow(), nullptr));
    std::printf("Keyboard layout %04x\n", LOWORD(layout));
    int keys = 0, wrong = 0;
    // All results keyToKeyCode can produce, found by asking it about every key.
    for (int vk = 1; vk < 0x120; vk++) for (bool e0 : { false, true }) {
        enumKeyCodes key = keyToKeyCode(static_cast<uint16_t>(vk), e0);
        if (key == KEY_Unknown) continue;
        keys++;
        Hotkey h = makeHotkey(key, 0);
        if (h.size() != 1) { std::printf("  cannot be pressed: 0x%x\n", (int)key); wrong++; continue; }
        if (h[0].kind == Stroke::Kind::VirtualKey) { if (h[0].code != key) { wrong++; std::printf("  wrong: 0x%x\n", (int)key); } continue; }
        bool ext = h[0].kind == Stroke::Kind::ScanExtended;
        // What Windows reports for that position, then Geode's own translation.
        UINT raw = MapVirtualKeyExW(h[0].code | (ext ? 0xE000 : 0), MAPVK_VSC_TO_VK_EX, layout);
        if (vk >= VK_NUMPAD0 && vk <= VK_DIVIDE) raw = vk; // Num Lock is on
        uint16_t again = remapPositionalKey(static_cast<uint16_t>(raw), h[0].code, ext ? RI_KEY_E0 : 0);
        if (again == VK_SHIFT) again = static_cast<uint16_t>(MapVirtualKeyExW(h[0].code, MAPVK_VSC_TO_VK_EX, layout));
        if (again == VK_CONTROL) again = ext ? VK_RCONTROL : VK_LCONTROL;
        if (again == VK_MENU) again = ext ? VK_RMENU : VK_LMENU;
        if (keyToKeyCode(again, ext) != key) { wrong++; std::printf("  0x%x comes back as 0x%x (position %x)\n", (int)key, (int)keyToKeyCode(again, ext), h[0].code); }
    }
    std::printf("%d keys checked\n", keys);
    check(keys > 100 && !wrong, "Every key from Geode arrives as the same key");
    check(makeHotkey(0x3E9, 0).empty() && makeHotkey(0, 0).empty() && makeHotkey(-1, 0).empty(), "Controller/empty gives no key");
    check(makeHotkey(VK_LCONTROL, 2).size() == 1, "Ctrl alone stays one key");
    check(makeHotkey(MOUSE_4, 0) == Hotkey{ { Stroke::Kind::MouseButton, XBUTTON1 } }, "Mouse button 4");

    HHOOK hk = SetWindowsHookExW(WH_KEYBOARD_LL, hook, GetModuleHandleW(nullptr), 0);
    auto live = [&](char const* name, int key, uint8_t mods, std::vector<DWORD> want) {
        auto got = press(makeHotkey(key, mods));
        std::printf("        %s:", name); for (auto& s : got) std::printf(" %lx%s", s.vk, s.flags & LLKHF_UP ? "^" : "v"); std::printf("\n");
        bool ok = got.size() == want.size() * 2;
        for (size_t i = 0; ok && i < want.size(); i++) ok = got[i].vk == want[i] && !(got[i].flags & LLKHF_UP)
            && got[got.size() - 1 - i].vk == want[i] && (got[got.size() - 1 - i].flags & LLKHF_UP);
        check(ok, name);
    };
    HKL fg = GetKeyboardLayout(GetWindowThreadProcessId(GetForegroundWindow(), nullptr));
    DWORD posY = MapVirtualKeyExW(0x15, MAPVK_VSC_TO_VK_EX, fg);
    std::printf("Key to the right of T is: %c\n", (char)posY);
    live("F3", KEY_F3, 0, { VK_F3 });
    live("Key to the right of T", KEY_Y, 0, { posY });
    live("Ctrl+Shift+D", KEY_D, 3, { VK_LCONTROL, VK_LSHIFT, 'D' });
    live("Alt+F9", KEY_F9, 4, { VK_LMENU, VK_F9 });
    live("Insert", KEY_Insert, 0, { VK_INSERT });
    live("Num /", KEY_Divide, 0, { VK_DIVIDE });
    live("Pause", KEY_Pause, 0, { VK_PAUSE });
    live("Right Ctrl", KEY_RightControl, 2, { VK_RCONTROL });
    live("F13", KEY_F13, 0, { VK_F13 });
    live("F24", KEY_F24, 0, { VK_F24 });
    UnhookWindowsHookEx(hk);
    std::printf("\n%d failed\n", failed);
    return failed != 0;
}
