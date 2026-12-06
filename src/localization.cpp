#include "localization.hpp"

#include <windows.h>

namespace ds3 {
namespace {

#ifdef DS3_HOTKEY_TEST_PROFILE
constexpr wchar_t settings_path[] = L"Software\\DarkSouls3Trainer\\IsolatedHotkeyTest";
#else
constexpr wchar_t settings_path[] = L"Software\\DarkSouls3Trainer";
#endif
constexpr wchar_t language_name[] = L"UiLanguage";

} // namespace

Language load_ui_language() {
    DWORD value = 0;
    DWORD bytes = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, settings_path, language_name, RRF_RT_REG_DWORD, nullptr, &value, &bytes) ==
            ERROR_SUCCESS && value == 1)
        return Language::en;
    return Language::zh;
}

bool save_ui_language(Language language) {
    const DWORD value = language == Language::en ? 1 : 0;
    return RegSetKeyValueW(HKEY_CURRENT_USER, settings_path, language_name, REG_DWORD, &value, sizeof(value)) ==
           ERROR_SUCCESS;
}

} // namespace ds3
