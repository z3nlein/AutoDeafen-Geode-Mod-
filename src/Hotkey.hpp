#pragma once

#include <cstdint>
#include <vector>

// One key as the keyboard would send it. Physical positions (scan codes) are used
// because Geode names keys by their position on a US keyboard: on a German one the
// Z key is reported as "Y". Windows turns the position back into the right letter.
struct Stroke {
    enum class Kind : uint8_t { Scan, ScanExtended, VirtualKey, MouseButton };
    Kind kind;
    uint16_t code;
    bool operator==(Stroke const&) const = default;
};

// Pressed in this order and released in reverse. Empty: no hotkey.
using Hotkey = std::vector<Stroke>;

// key and modifiers are the numbers in geode::Keybind. Returns an empty hotkey
// for anything Windows cannot be asked to press, such as controller buttons.
Hotkey makeHotkey(int key, uint8_t modifiers);

void pressHotkey(Hotkey const& hotkey);
