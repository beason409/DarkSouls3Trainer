#include "catalog_search.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <unordered_map>
#include <windows.h>

namespace ds3 {
namespace {

constexpr std::wstring_view whitespace = L" \t\r\n";

void normalize(std::wstring& normalized) {
    for (auto& character : normalized) {
        if (character >= L'\uff01' && character <= L'\uff5e') character -= L'\ufee0';
        if (character == L'\u3000') character = L' ';
        if (character == L'\u2019') character = L'\'';
        if (character >= L'A' && character <= L'Z') character += L'a' - L'A';
    }
    if (!normalized.empty()) CharLowerBuffW(normalized.data(), static_cast<DWORD>(normalized.size()));
}

char pinyin_letter(wchar_t character) {
    if ((character >= L'a' && character <= L'z') || (character >= L'0' && character <= L'9'))
        return static_cast<char>(character);
    switch (character) {
    case L'ā': case L'á': case L'ǎ': case L'à': return 'a';
    case L'ē': case L'é': case L'ě': case L'è': case L'ê': return 'e';
    case L'ī': case L'í': case L'ǐ': case L'ì': return 'i';
    case L'ō': case L'ó': case L'ǒ': case L'ò': return 'o';
    case L'ū': case L'ú': case L'ǔ': case L'ù': return 'u';
    case L'ü': case L'ǖ': case L'ǘ': case L'ǚ': case L'ǜ': return 'v';
    case L'ń': case L'ň': case L'ǹ': return 'n';
    case L'ḿ': return 'm';
    default: return 0;
    }
}

std::string compact_pinyin(std::wstring_view text) {
    std::string compact;
    for (const auto character : text) {
        if (const char letter = pinyin_letter(character)) {
            compact.push_back(letter);
        } else if ((character == L':' || character == L'\u0308') && !compact.empty() && compact.back() == 'u') {
            compact.back() = 'v';
        } else if (whitespace.find(character) == std::wstring_view::npos && character != L'\'' && character != L'-' &&
                   (character < L'\u0300' || character > L'\u036f')) {
            return {};
        }
    }
    return compact;
}

bool is_han(wchar_t character) {
    return (character >= L'\u3400' && character <= L'\u4dbf') || (character >= L'\u4e00' && character <= L'\u9fff') ||
           (character >= L'\uf900' && character <= L'\ufaff');
}

class PinyinCache {
public:
    PinyinCache() {
        // Windows 10 1903 and later include the combined ICU library. The direct text index is always available.
        library_ = LoadLibraryExW(L"icu.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!library_) return;
        const auto open = std::bit_cast<Open>(GetProcAddress(library_, "utrans_openU"));
        translate_ = std::bit_cast<Translate>(GetProcAddress(library_, "utrans_transUChars"));
        close_ = std::bit_cast<Close>(GetProcAddress(library_, "utrans_close"));
        if (open && translate_ && close_) {
            std::int32_t error = 0;
            transliterator_ = open(L"Han-Latin", -1, 0, nullptr, 0, nullptr, &error);
            if (error > 0 && transliterator_) {
                close_(transliterator_);
                transliterator_ = nullptr;
            }
        }
    }

    ~PinyinCache() {
        if (transliterator_) close_(transliterator_);
        if (library_) FreeLibrary(library_);
    }

    const std::string& syllable(wchar_t character) {
        const auto [entry, inserted] = syllables_.try_emplace(character);
        if (!inserted || !transliterator_) return entry->second;
        std::array<wchar_t, 32> buffer{character};
        std::int32_t size = 1;
        std::int32_t end = size;
        std::int32_t error = 0;
        translate_(transliterator_, buffer.data(), &size, static_cast<std::int32_t>(buffer.size()), 0, &end, &error);
        if (error <= 0 && size >= 0 && size < static_cast<std::int32_t>(buffer.size()))
            entry->second = compact_pinyin({buffer.data(), static_cast<std::size_t>(size)});
        return entry->second;
    }

private:
    using Open = void* (__cdecl*)(const wchar_t*, std::int32_t, std::int32_t, const wchar_t*, std::int32_t,
                                 void*, std::int32_t*);
    using Translate = void (__cdecl*)(const void*, wchar_t*, std::int32_t*, std::int32_t, std::int32_t,
                                     std::int32_t*, std::int32_t*);
    using Close = void (__cdecl*)(void*);

    HMODULE library_{};
    Translate translate_{};
    Close close_{};
    void* transliterator_{};
    std::unordered_map<wchar_t, std::string> syllables_;
};

std::string_view catalog_pronunciation(wchar_t character, std::wstring_view following, std::string_view syllable) {
    // ICU's single-character reading is zhang. Equipment names use chang in terms such as 长剑 and 长袍.
    if (!syllable.empty() && (character == L'长' || character == L'長') && !following.empty() &&
        std::wstring_view(L"剑劍枪槍矛戟弓袍裤褲靴柄刀矢").find(following.front()) != std::wstring_view::npos)
        return "chang";
    return syllable;
}

void add_phonetics(CatalogSearchKey& key, std::wstring_view field) {
    if (!std::ranges::any_of(field, is_han)) return;
    static thread_local PinyinCache cache;
    const auto full_start = key.pinyin.size();
    const auto initials_start = key.initials.size();
    bool ascii_word = false;
    bool transliterated = false;
    for (std::size_t i = 0; i < field.size(); ++i) {
        const auto character = field[i];
        if (is_han(character)) {
            ascii_word = false;
            const auto& original = cache.syllable(character);
            const auto syllable = catalog_pronunciation(character, field.substr(i + 1), original);
            if (!syllable.empty()) {
                key.pinyin.append(syllable);
                key.initials.push_back(syllable.front());
                transliterated = true;
            } else {
                key.pinyin.push_back('\n');
                key.initials.push_back('\n');
            }
        } else if (const char letter = pinyin_letter(character)) {
            key.pinyin.push_back(letter);
            if (!ascii_word || (letter >= '0' && letter <= '9')) key.initials.push_back(letter);
            ascii_word = true;
        } else {
            ascii_word = false;
        }
    }
    if (!transliterated) {
        key.pinyin.resize(full_start);
        key.initials.resize(initials_start);
        return;
    }
    key.pinyin.push_back('\n');
    key.initials.push_back('\n');
    if (key.pinyin.find('v', full_start) != std::string::npos) {
        auto unmarked = key.pinyin.substr(full_start);
        std::ranges::replace(unmarked, 'v', 'u');
        key.pinyin.append(unmarked);
    }
}

bool term_matches(const CatalogSearchKey& key, const CatalogSearchTerm& term) {
    return key.text.find(term.text) != std::wstring::npos ||
           (!term.pinyin.empty() && (key.pinyin.find(term.pinyin) != std::string::npos ||
                                    key.initials.find(term.pinyin) != std::string::npos));
}

} // namespace

CatalogSearchKey make_catalog_search_key(std::initializer_list<std::wstring_view> fields) {
    CatalogSearchKey key;
    std::size_t length = 0;
    for (const auto field : fields)
        if (!field.empty()) length += field.size() + 1;
    key.text.reserve(length);
    for (const auto field : fields)
        if (!field.empty()) key.text.append(field).push_back(L'\n');
    // Normalize once per row. Keep phonetic boundaries between fields and aliases.
    normalize(key.text);
    std::size_t offset = 0;
    for (const auto field : fields) {
        if (field.empty()) continue;
        add_phonetics(key, std::wstring_view(key.text).substr(offset, field.size()));
        offset += field.size() + 1;
    }
    return key;
}

CatalogSearchQuery make_catalog_search_query(std::wstring_view query) {
    CatalogSearchQuery parsed;
    std::wstring normalized(query);
    normalize(normalized);
    const auto start = normalized.find_first_not_of(whitespace);
    if (start == std::wstring::npos) return parsed;
    const std::wstring_view trimmed(normalized.data() + start, normalized.find_last_not_of(whitespace) - start + 1);
    parsed.phrase = {std::wstring(trimmed), compact_pinyin(trimmed)};
    if (trimmed.find_first_of(whitespace) != std::wstring::npos) {
        for (std::size_t word_start = 0; word_start < trimmed.size();) {
            const auto word_end = trimmed.find_first_of(whitespace, word_start);
            const auto word = trimmed.substr(word_start, word_end == std::wstring::npos ? word_end : word_end - word_start);
            parsed.words.push_back({std::wstring(word), compact_pinyin(word)});
            if (word_end == std::wstring::npos) break;
            word_start = trimmed.find_first_not_of(whitespace, word_end);
        }
    }
    return parsed;
}

bool catalog_matches(const CatalogSearchKey& key, const CatalogSearchQuery& query) {
    return query.empty() || term_matches(key, query.phrase) ||
           (query.words.size() > 1 && std::ranges::all_of(query.words, [&](const auto& term) { return term_matches(key, term); }));
}

} // namespace ds3
