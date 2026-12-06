#pragma once

#include <memory>
#include <string>
#include <vector>
#include <windows.h>

namespace ds3 {

enum class CatalogAccessibleAction : unsigned {
    focus_list, focus_row, select_row, clear_selection, reveal_row, scroll_to
};

struct CatalogAccessibleRow {
    std::wstring name, category, id;
};

struct CatalogAccessibleView {
    int width{}, height{}, top{}, row_height{}, page_rows{};
    int selected{-1}, focused{-1};
    bool visible{}, enabled{}, has_focus{};
};

class CatalogAccessibility {
public:
    CatalogAccessibility() = default;
    ~CatalogAccessibility();
    CatalogAccessibility(const CatalogAccessibility&) = delete;
    CatalogAccessibility& operator=(const CatalogAccessibility&) = delete;

    bool active() const { return root_ != nullptr; }
    bool attach(HWND list, HWND recipient, UINT message);
    LRESULT object(WPARAM wparam, LPARAM lparam) const;
    void publish_rows(std::wstring name, std::vector<CatalogAccessibleRow> rows, CatalogAccessibleView view);
    void publish_view(CatalogAccessibleView view);
    bool matches(WPARAM revision) const;
    void detach();

private:
    struct State;
    class Provider;
    std::shared_ptr<State> state_;
    Provider* root_{};
};

}
