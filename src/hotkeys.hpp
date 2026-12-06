#pragma once

#include "localization.hpp"

#include <span>
#include <string>
#include <windows.h>

namespace ds3 {

struct Hotkey {
    UINT key{};
    UINT modifiers{};

    bool operator==(const Hotkey&) const = default;
};

bool valid_hotkey(Hotkey hotkey);
std::wstring hotkey_name(Hotkey hotkey, Language language = Language::zh);
void load_hotkeys(std::span<Hotkey> bindings);
bool save_hotkeys(std::span<const Hotkey> bindings);

} // namespace ds3
