#pragma once

#include <string>
#include <utility>

namespace ds3 {

enum class Language { zh, en };

constexpr const wchar_t* localized(Language language, const wchar_t* zh, const wchar_t* en) {
    return language == Language::en ? en : zh;
}

struct Phrase {
    const wchar_t* zh;
    const wchar_t* en;

    constexpr const wchar_t* get(Language language) const { return localized(language, zh, en); }
};

struct LocalizedText {
    std::wstring zh;
    std::wstring en;

    LocalizedText() = default;
    LocalizedText(const wchar_t* neutral) : zh(neutral) {}
    LocalizedText(std::wstring neutral) : zh(std::move(neutral)) {}
    LocalizedText(std::wstring chinese, std::wstring english)
        : zh(std::move(chinese)), en(std::move(english)) {}

    const std::wstring& get(Language language) const { return language == Language::en && !en.empty() ? en : zh; }
    bool empty() const { return zh.empty() && en.empty(); }
    void clear() { zh.clear(); en.clear(); }
    bool operator==(const LocalizedText&) const = default;
};

Language load_ui_language();
bool save_ui_language(Language language);

} // namespace ds3
