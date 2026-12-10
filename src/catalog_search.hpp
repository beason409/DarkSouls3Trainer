#pragma once

#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

namespace ds3 {

struct CatalogSearchKey {
    std::wstring text;
    std::string pinyin;
    std::string initials;
};

struct CatalogSearchTerm {
    std::wstring text;
    std::string pinyin;
};

struct CatalogSearchQuery {
    CatalogSearchTerm phrase;
    std::vector<CatalogSearchTerm> words;

    bool empty() const { return phrase.text.empty(); }
};

CatalogSearchKey make_catalog_search_key(std::initializer_list<std::wstring_view> fields);
CatalogSearchQuery make_catalog_search_query(std::wstring_view query);
bool catalog_matches(const CatalogSearchKey& key, const CatalogSearchQuery& query);

} // namespace ds3
