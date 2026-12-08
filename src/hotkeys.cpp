#include "hotkeys.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cwchar>
#include <iterator>
#include <vector>

namespace ds3 {
namespace {

#ifdef DS3_HOTKEY_TEST_PROFILE
constexpr wchar_t settings_path[] = L"Software\\DarkSouls3Trainer\\IsolatedHotkeyTest";
#else
constexpr wchar_t settings_path[] = L"Software\\DarkSouls3Trainer";
#endif
constexpr wchar_t settings_name[] = L"HotkeysV3";
constexpr wchar_t previous_settings_name[] = L"HotkeysV2";
constexpr wchar_t legacy_settings_name[] = L"HotkeysV1";
constexpr UINT modifier_mask = MOD_CONTROL | MOD_ALT | MOD_SHIFT;

bool valid_bindings(std::span<const Hotkey> bindings) {
    for (auto it = bindings.begin(); it != bindings.end(); ++it) {
        if (!valid_hotkey(*it) || (it->key && std::find(bindings.begin(), it, *it) != it)) return false;
    }
    return true;
}

bool read_bindings(const wchar_t* name, std::span<Hotkey> bindings) {
    std::vector<std::uint16_t> data(bindings.size());
    const DWORD expected_bytes = static_cast<DWORD>(data.size() * sizeof(data[0]));
    DWORD bytes = expected_bytes;
    if (RegGetValueW(HKEY_CURRENT_USER, settings_path, name, RRF_RT_REG_BINARY, nullptr, data.data(), &bytes) !=
            ERROR_SUCCESS || bytes != expected_bytes)
        return false;
    std::vector<Hotkey> loaded;
    loaded.reserve(data.size());
    for (const auto value : data) loaded.push_back({static_cast<UINT>(value & 0xff), static_cast<UINT>(value >> 8)});
    if (!valid_bindings(loaded)) return false;
    std::ranges::copy(loaded, bindings.begin());
    return true;
}

std::wstring key_name(UINT key, Language language) {
    if (key >= VK_NUMPAD0 && key <= VK_NUMPAD9)
        return localized(language, L"小键盘 ", L"Numpad ") + std::to_wstring(key - VK_NUMPAD0);
    if (key >= VK_F1 && key <= VK_F24)
        return L"F" + std::to_wstring(key - VK_F1 + 1);
    if ((key >= 'A' && key <= 'Z') || (key >= '0' && key <= '9'))
        return std::wstring(1, static_cast<wchar_t>(key));
    switch (key) {
    case VK_ADD: return localized(language, L"小键盘 +", L"Numpad +");
    case VK_SUBTRACT: return localized(language, L"小键盘 −", L"Numpad −");
    case VK_MULTIPLY: return localized(language, L"小键盘 *", L"Numpad *");
    case VK_DIVIDE: return localized(language, L"小键盘 /", L"Numpad /");
    case VK_DECIMAL: return localized(language, L"小键盘 .", L"Numpad .");
    case VK_SEPARATOR: return localized(language, L"小键盘分隔键", L"Numpad Separator");
    case VK_PRIOR: return L"Page Up";
    case VK_NEXT: return L"Page Down";
    case VK_HOME: return L"Home";
    case VK_END: return L"End";
    case VK_DELETE: return L"Delete";
    case VK_INSERT: return L"Insert";
    case VK_LEFT: return L"←";
    case VK_RIGHT: return L"→";
    case VK_UP: return L"↑";
    case VK_DOWN: return L"↓";
    case VK_BACK: return L"Backspace";
    default: break;
    }
    const UINT scan = MapVirtualKeyW(key, MAPVK_VK_TO_VSC_EX);
    const LONG param = static_cast<LONG>(((scan & 0xff) << 16) | ((scan & 0xff00) == 0xe000 ? 0x01000000 : 0));
    wchar_t name[32]{};
    if (GetKeyNameTextW(param, name, static_cast<int>(std::size(name))) > 0) return name;
    return localized(language, L"键 ", L"Key ") + std::to_wstring(key);
}

} // namespace

bool valid_hotkey(Hotkey hotkey) {
    if (!hotkey.key) return !hotkey.modifiers;
    if (hotkey.modifiers & ~modifier_mask) return false;
    if (hotkey.key == VK_F4 && (hotkey.modifiers & MOD_ALT)) return false;
    if (hotkey.key == VK_DELETE && (hotkey.modifiers & (MOD_CONTROL | MOD_ALT)) == (MOD_CONTROL | MOD_ALT))
        return false;
    const UINT key = hotkey.key;
    if ((key >= 'A' && key <= 'Z') || (key >= '0' && key <= '9') ||
        (key >= VK_NUMPAD0 && key <= VK_NUMPAD9) || (key >= VK_F1 && key <= VK_F24) ||
        (key >= VK_MULTIPLY && key <= VK_DIVIDE) || (key >= VK_PRIOR && key <= VK_DOWN))
        return true;
    switch (key) {
    case VK_INSERT: case VK_DELETE: case VK_BACK:
    case VK_OEM_1: case VK_OEM_PLUS: case VK_OEM_COMMA: case VK_OEM_MINUS: case VK_OEM_PERIOD:
    case VK_OEM_2: case VK_OEM_3: case VK_OEM_4: case VK_OEM_5: case VK_OEM_6: case VK_OEM_7: case VK_OEM_102:
        return true;
    default:
        return false;
    }
}

std::wstring hotkey_name(Hotkey hotkey, Language language) {
    if (!hotkey.key) return localized(language, L"未绑定", L"Unbound");
    std::wstring text;
    if (hotkey.modifiers & MOD_CONTROL) text += L"Ctrl + ";
    if (hotkey.modifiers & MOD_ALT) text += L"Alt + ";
    if (hotkey.modifiers & MOD_SHIFT) text += L"Shift + ";
    return text + key_name(hotkey.key, language);
}

void load_hotkeys(std::span<Hotkey> bindings) {
    if (read_bindings(settings_name, bindings)) return;

    std::array<Hotkey, 29> previous{};
    if (bindings.size() != previous.size() + 1) return;
    if (!read_bindings(previous_settings_name, previous)) {
        // Keep the former poison binding for combined status immunity.
        std::array<Hotkey, 31> legacy{};
        constexpr std::size_t terrain_slot = 16;
        constexpr std::size_t old_enemy_freeze_slot = 19;
        if (!read_bindings(legacy_settings_name, legacy)) return;
        std::copy_n(legacy.begin(), terrain_slot, previous.begin());
        std::copy(legacy.begin() + old_enemy_freeze_slot, legacy.end(), previous.begin() + terrain_slot + 1);
        previous[terrain_slot] = bindings[terrain_slot];
        if (previous[terrain_slot].key && std::ranges::count(previous, previous[terrain_slot]) > 1)
            previous[terrain_slot] = {};
    }

    // God Mode is the last feature. The pause shortcut still follows all features.
    std::copy_n(previous.begin(), previous.size() - 1, bindings.begin());
    bindings.back() = previous.back();
    auto& god_mode = bindings[previous.size() - 1];
    if (god_mode.key && std::ranges::count(bindings, god_mode) > 1) god_mode = {};
}

bool save_hotkeys(std::span<const Hotkey> bindings) {
    if (!valid_bindings(bindings)) return false;
    std::vector<std::uint16_t> data;
    data.reserve(bindings.size());
    for (const auto binding : bindings)
        data.push_back(static_cast<std::uint16_t>((binding.modifiers << 8) | binding.key));
    return RegSetKeyValueW(HKEY_CURRENT_USER, settings_path, settings_name, REG_BINARY, data.data(),
                           static_cast<DWORD>(data.size() * sizeof(data[0]))) == ERROR_SUCCESS;
}

} // namespace ds3
