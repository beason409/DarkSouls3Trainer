#include "catalog_search.hpp"

#include <cstdio>
#include <windows.h>

namespace {

int failures = 0;

void expect(bool matched, const char* label) {
    if (!matched) {
        std::fprintf(stderr, "FAIL %s\n", label);
        ++failures;
    }
}

bool matches(const ds3::CatalogSearchKey& key, std::wstring_view input) {
    return ds3::catalog_matches(key, ds3::make_catalog_search_query(input));
}

} // namespace

int main() {
    using ds3::make_catalog_search_key;
    const auto ember = make_catalog_search_key({L"Ember", L"余火", L"道具", L"Goods", L"0x400001F4", L"1073742324", L"余烬"});
    const auto farron = make_catalog_search_key({L"Farron Coal", L"法兰余烬", L"道具", L"Goods", L"0x40000837"});
    const auto giant = make_catalog_search_key({L"Giant's Coal", L"巨人余烬", L"道具", L"Goods", L"0x40000839"});
    const auto profaned = make_catalog_search_key({L"Profaned Coal", L"罪业余烬", L"道具", L"Goods", L"0x4000083A"});
    const auto sage = make_catalog_search_key({L"Sage's Coal", L"老者余烬", L"道具", L"Goods", L"0x40000838"});
    const auto arrow = make_catalog_search_key({L"Dark Arrow", L"暗箭", L"箭矢与弩箭", L"Ammunition", L"0x00061D3C"});
    const auto blossom = make_catalog_search_key({L"Green Blossom", L"绿花草", L"道具", L"Goods", L"0x40000104"});
    const auto sword = make_catalog_search_key({L"Black Knight Greatsword", L"黑骑士大剑", L"武器", L"Weapons", L"Weapon", L"0x005D8950"});
    const auto long_sword = make_catalog_search_key({L"Blessed Longsword", L"祝福长剑", L"武器", L"Weapons", L"0x001EB108"});
    const auto gesture = make_catalog_search_key({L"Point Forward", L"向前指", L"肢体动作", L"Gestures", L"Gesture"});
    const auto fields = make_catalog_search_key({L"", L"ＦＩＲＥ", L"", L"余烬", L"长剑", L"God’s", L""});
    expect(fields.text == L"fire\n余烬\n长剑\ngod's\n" && matches(fields, L"fire 长剑") &&
           !matches(fields, L"fire余") && !matches(fields, L"烬长"), "empty aliases and text field boundaries");

    expect(matches(ember, L"ＥＭＢＥＲ") && matches(ember, L"余火") && matches(ember, L"余烬"),
           "visible English and Chinese names plus alias");
    expect(matches(farron, L"余烬") && matches(giant, L"余烬") && matches(profaned, L"余烬") && matches(sage, L"余烬"),
           "the four distinct coal rows are naturally searchable");
    expect(matches(sword, L"Weapons") && matches(sword, L"武器") && matches(sword, L"weapon") &&
           matches(arrow, L"Ammunition") && matches(gesture, L"肢体动作") && matches(gesture, L"Gestures"),
           "both category labels and legacy category key");
    expect(matches(sword, L"KNIGHT GREAT") && matches(sword, L"骑士大"), "internal English and Chinese phrases");
    expect(matches(ember, L"Ember 道具") && matches(sword, L"大剑 weapon"), "mixed-language terms");
    expect(matches(ember, L"0X400001f4") && matches(ember, L"001F4") && matches(ember, L"1073742324") &&
           !matches(arrow, L"400001F4"), "case-insensitive hexadecimal, partial ID and decimal ID");
    expect(matches(ember, L"") && matches(ember, L" \t　 ") && !matches(ember, L"xyzzy nonexistent"),
           "empty input and no result");

    if (GetModuleHandleW(L"icu.dll")) {
        expect(matches(fields, L"yujin") && matches(fields, L"changjian") && !matches(fields, L"jinchang"),
               "pinyin must not join neighboring fields");
        expect(matches(ember, L"yujin") && matches(ember, L"yu jin") && matches(ember, L"jin") &&
               matches(ember, L"yj"), "compact, spaced, internal syllable and initials for Ember alias");
        expect(matches(farron, L"yujin") && matches(giant, L"yujin") && matches(profaned, L"yujin") && matches(sage, L"yujin"),
               "phonetic substring finds the four coal rows");
        expect(matches(arrow, L"jianshiyunujian") && matches(arrow, L"jsynj"), "ammunition category Pinyin and initials");
        expect(matches(gesture, L"zhitidongzuo") && matches(gesture, L"ztdz"), "gesture category Pinyin and initials");
        expect(matches(ember, L"y") && matches(ember, L"yu") && matches(ember, L"yuj") &&
               matches(ember, L"yuji") && matches(ember, L"yujin") && !matches(ember, L"yujinx"),
               "successive partial input produces independent current results");
        expect(matches(blossom, L"lvhuacao") && matches(blossom, L"lǜ huacao") && matches(blossom, L"lǚhuacao") &&
               matches(blossom, L"luhuacao") && matches(blossom, L"lu:huacao"), "umlaut and tone Pinyin aliases");
        expect(matches(sword, L"qishidajian") && matches(sword, L"shidaj") && matches(sword, L"hqsdj") &&
               matches(sword, L"qishi 大剑"), "internal Pinyin phrase, initials and mixed Pinyin/Chinese terms");
        expect(matches(long_sword, L"changjian") && matches(long_sword, L"zhufuchang"), "contextual syllable in Longsword");
    } else {
        expect(!matches(ember, L"yujin") && matches(ember, L"余烬"), "direct search on Windows without combined ICU");
        std::puts("INFO combined Windows ICU unavailable; checked direct-text fallback");
    }

    if (!failures) std::puts("PASS catalogue searches, category aliases, IDs and Pinyin");
    return failures ? 1 : 0;
}
