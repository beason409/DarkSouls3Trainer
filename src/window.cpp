#include "window.hpp"
#include "app.hpp"
#include "catalog_accessibility.hpp"
#include "hotkeys.hpp"
#include "item_timing.hpp"

#include <commctrl.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <uiautomationcore.h>
#include <uiautomationcoreapi.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cwchar>
#include <cwctype>
#include <deque>
#include <functional>
#include <future>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace ds3 {
namespace {

constexpr wchar_t window_class[] = L"Ds3TrainerWindow";
constexpr wchar_t github_repository[] = L"https://github.com/beason409/DarkSouls3Trainer";
constexpr int icon_resource = 101;
constexpr int nav_id = 100;
constexpr int unlock_id = 110;
constexpr int search_id = 111;
constexpr int category_id = 112;
constexpr int item_list_id = 113;
constexpr int quantity_id = 114;
constexpr int grant_id = 115;
constexpr int souls_id = 116;
constexpr int speed_id = 117;
constexpr int item_receipt_id = 118;
constexpr int item_previous_page_id = 119;
constexpr int item_next_page_id = 120;
constexpr int item_page_caption_id = 121;
constexpr int language_id = 123;
constexpr int apply_attributes_id = 124;
constexpr int online_warning_id = 125;
constexpr int github_id = 126;
constexpr int collection_filter_id = 127;
constexpr int collection_list_id = 128;
constexpr int collection_group_id = 130;
constexpr int action_id = 200;
constexpr int hotkey_bind_id = 400;
constexpr int attribute_value_id = 500;
constexpr int status_timer = 1;
constexpr int hotkey_timer = 2;
constexpr int item_filter_timer = 3;
constexpr int item_page_timer = 4;
constexpr int layout_timer = 5;
constexpr int item_wheel_timer = 6;
constexpr int item_thumb_timer = 7;
constexpr UINT item_selection_message = WM_APP + 1;
constexpr UINT item_accessibility_message = WM_APP + 2;
constexpr UINT app_work_message = WM_APP + 3;
constexpr UINT item_filter_delay_ms = 65;
constexpr UINT ui_frame_ms = 16;
constexpr UINT drag_frame_ms = 10;
constexpr UINT hotkey_poll_ms = 16;
constexpr UINT idle_hotkey_poll_ms = 100;
constexpr UINT active_status_poll_ms = 60;
constexpr UINT idle_status_poll_ms = 250;
constexpr std::size_t catalog_page_size = 100;
constexpr int rail_width = 206;
constexpr int mode_button_width = 166;
constexpr int language_button_width = 78;
constexpr int header_button_gap = 10;
constexpr int numeric_input_limit = 32;
constexpr int collection_sidebar_width = 256;
constexpr int collection_gap = 18;
constexpr int collection_status_width = 86;
constexpr ULONGLONG collection_sample_ms = 1000;

constexpr COLORREF canvas = RGB(23, 27, 29);
constexpr COLORREF rail = RGB(30, 36, 39);
constexpr COLORREF surface = RGB(37, 43, 46);
constexpr COLORREF surface_hover = RGB(48, 55, 58);
constexpr COLORREF line_color = RGB(61, 68, 70);
constexpr COLORREF primary = RGB(243, 237, 228);
constexpr COLORREF secondary = RGB(180, 186, 183);
constexpr COLORREF muted = RGB(143, 151, 149);
constexpr COLORREF accent = RGB(232, 173, 104);
constexpr COLORREF accent_surface = RGB(69, 52, 38);
constexpr COLORREF live = RGB(161, 206, 173);

constexpr Phrase online_warning{
    L"请不要在联机模式下使用，可能导致游戏崩溃。",
    L"Do not use in online mode. Online use may crash the game."};

enum class Page { combat, resources, stats, items, collections };
enum class ToggleState { off, preset, waiting, applied };
enum class ItemFilter { initial, search, category };

struct PageInfo {
    Phrase nav;
    Phrase description;
    Phrase first_column;
    Phrase second_column;
};

constexpr PageInfo pages[] = {
    {{L"生存与战斗", L"Survival & Combat"}, {L"角色状态、装备、地形与敌人行为", L"Character, equipment, terrain and enemy behavior"},
     {L"角色与装备", L"Character & Equipment"}, {L"战斗与异常状态", L"Combat & Status Effects"}},
    {{L"资源与传送", L"Resources & Travel"}, {L"魂、消耗品、坐标与角色动作速度", L"Souls, consumables, position and action speed"},
     {L"魂与物品", L"Souls & Items"}, {L"位置与动作速度", L"Position & Action Speed"}},
    {{L"角色属性", L"Attributes"}, {L"输入目标数值并应用，等级随属性更新", L"Enter new values and apply them to update your attributes and level"},
     {L"生存属性", L"Survival Attributes"}, {L"战斗属性", L"Combat Attributes"}},
    {{L"物品添加", L"Add Items"}, {L"按分类、名称或物品 ID 筛选", L"Filter by category, name or item ID"},
     {L"", L""}, {L"", L""}},
    {{L"收集成就", L"Collections"}, {L"载入角色后自动读取收集进度", L"Collection progress updates while a character is loaded"},
     {L"", L""}, {L"", L""}},
};

struct Feature {
    Action action;
    Page page;
    int column;
    int row;
    Phrase label;
    Hotkey default_hotkey;
    bool toggle;
};

constexpr Feature features[] = {
    {Action::health, Page::combat, 0, 0, {L"无限生命", L"Infinite Health"}, {VK_NUMPAD1, 0}, true},
    {Action::focus, Page::combat, 0, 1, {L"无限专注", L"Infinite FP"}, {VK_NUMPAD2, 0}, true},
    {Action::stamina, Page::combat, 0, 2, {L"无限体力", L"Infinite Stamina"}, {VK_NUMPAD3, 0}, true},
    {Action::items_unlimited, Page::resources, 0, 0, {L"物品不减 / 无限物品", L"Infinite Items"}, {VK_NUMPAD4, 0}, true},
    {Action::weight, Page::combat, 0, 3, {L"负重清零", L"Zero Equip Load"}, {VK_NUMPAD5, 0}, true},
    {Action::durability, Page::combat, 0, 4, {L"装备无限耐久", L"Infinite Durability"}, {VK_NUMPAD6, 0}, true},
    {Action::drop_rate, Page::resources, 0, 1, {L"普通掉落必出", L"Guaranteed Drops"}, {VK_NUMPAD7, 0}, true},
    {Action::souls_unlimited, Page::resources, 0, 2, {L"无限魂", L"Infinite Souls"}, {VK_NUMPAD8, 0}, true},
    {Action::souls_add, Page::resources, 0, 3, {L"增加魂", L"Add Souls"}, {VK_NUMPAD9, 0}, false},
    {Action::one_hit, Page::combat, 1, 0, {L"一击必杀", L"One-Hit Kill"}, {VK_NUMPAD0, 0}, true},
    {Action::position_save, Page::resources, 1, 0, {L"保存位置", L"Save Position"}, {VK_DECIMAL, 0}, false},
    {Action::position_warp, Page::resources, 1, 1, {L"瞬间转移", L"Teleport"}, {VK_ADD, 0}, false},
    {Action::position_undo, Page::resources, 1, 2, {L"撤销瞬移", L"Undo Teleport"}, {VK_SUBTRACT, 0}, false},
    {Action::speed, Page::resources, 1, 3, {L"角色动作速度", L"Action Speed"}, {VK_PRIOR, 0}, true},
    {Action::souls_keep, Page::resources, 0, 4, {L"死亡不掉落魂", L"Keep Souls on Death"}, {VK_NEXT, 0}, true},
    {Action::status_immunity, Page::combat, 1, 1, {L"免疫异常状态", L"Status Immunity"}, {VK_NUMPAD1, MOD_ALT}, true},
    {Action::terrain_immunity, Page::combat, 1, 2, {L"免疫地形影响", L"Terrain Immunity"}, {VK_NUMPAD2, MOD_ALT}, true},
    {Action::enemy_freeze, Page::combat, 1, 3, {L"敌人保持待机", L"Keep Enemies Idle"}, {VK_NUMPAD5, MOD_ALT}, true},
    {Action::vigor, Page::stats, 0, 0, {L"生命力 +5", L"Vigor +5"}, {VK_NUMPAD1, MOD_CONTROL}, false},
    {Action::attunement, Page::stats, 0, 1, {L"集中力 +5", L"Attunement +5"}, {VK_NUMPAD2, MOD_CONTROL}, false},
    {Action::endurance, Page::stats, 0, 2, {L"持久力 +5", L"Endurance +5"}, {VK_NUMPAD3, MOD_CONTROL}, false},
    {Action::vitality, Page::stats, 0, 3, {L"体力 +5", L"Vitality +5"}, {VK_NUMPAD4, MOD_CONTROL}, false},
    {Action::strength, Page::stats, 1, 0, {L"力气 +5", L"Strength +5"}, {VK_NUMPAD5, MOD_CONTROL}, false},
    {Action::dexterity, Page::stats, 1, 1, {L"敏捷 +5", L"Dexterity +5"}, {VK_NUMPAD6, MOD_CONTROL}, false},
    {Action::intelligence, Page::stats, 1, 2, {L"智力 +5", L"Intelligence +5"}, {VK_NUMPAD7, MOD_CONTROL}, false},
    {Action::faith, Page::stats, 1, 3, {L"信仰 +5", L"Faith +5"}, {VK_NUMPAD8, MOD_CONTROL}, false},
    {Action::luck, Page::stats, 1, 4, {L"运气 +5", L"Luck +5"}, {VK_NUMPAD9, MOD_CONTROL}, false},
    {Action::reset_level, Page::stats, 0, 4, {L"重置等级", L"Reset Level"}, {VK_NUMPAD0, MOD_CONTROL}, false},
    {Action::god_mode, Page::combat, 1, 4, {L"无敌模式", L"God Mode"}, {VK_NUMPAD6, MOD_ALT}, true},
};

constexpr std::size_t pause_hotkey_index = std::size(features);
constexpr int hotkey_toggle_id = hotkey_bind_id + static_cast<int>(pause_hotkey_index) + 1;
constexpr Phrase hotkey_capture_text{L"按新快捷键…", L"Press a key…"};
using HotkeyBindings = std::array<Hotkey, pause_hotkey_index + 1>;

constexpr HotkeyBindings default_hotkeys() {
    HotkeyBindings bindings{};
    for (std::size_t i = 0; i < std::size(features); ++i) bindings[i] = features[i].default_hotkey;
    bindings[pause_hotkey_index] = {VK_HOME, MOD_CONTROL | MOD_SHIFT};
    return bindings;
}

const wchar_t* binding_label(std::size_t index, Language language) {
    return index == pause_hotkey_index
        ? localized(language, L"暂停 / 恢复快捷键", L"Pause / Resume Hotkeys") : features[index].label.get(language);
}

std::wstring_view category_label(std::wstring_view category, Language language) {
    if (category == L"Weapon") return localized(language, L"武器", L"Weapons");
    if (category == L"Shield") return localized(language, L"盾牌", L"Shields");
    if (category == L"Ammunition") return localized(language, L"箭矢与弩箭", L"Ammunition");
    if (category == L"Armor") return localized(language, L"防具", L"Armor");
    if (category == L"Ring") return localized(language, L"戒指", L"Rings");
    if (category == L"Sorcery") return localized(language, L"魔法", L"Sorceries");
    if (category == L"Pyromancy") return localized(language, L"咒术", L"Pyromancies");
    if (category == L"Miracle") return localized(language, L"奇迹", L"Miracles");
    if (category == L"Goods") return localized(language, L"道具", L"Goods");
    return category;
}

std::array<wchar_t, 9> item_hex(std::uint32_t id) {
    constexpr wchar_t digits[] = L"0123456789ABCDEF";
    std::array<wchar_t, 9> value{};
    for (int column = 7; column >= 0; --column) {
        value[column] = digits[id & 0xf];
        id >>= 4;
    }
    return value;
}

std::wstring lowercase(std::wstring value) {
    if (!value.empty()) CharLowerBuffW(value.data(), static_cast<DWORD>(value.size()));
    return value;
}

void fill(HDC dc, RECT rect, COLORREF color) {
    if (!RectVisible(dc, &rect)) return;
    SetDCBrushColor(dc, color);
    FillRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}

void stroke(HDC dc, RECT rect, COLORREF color) {
    if (!RectVisible(dc, &rect)) return;
    SetDCBrushColor(dc, color);
    FrameRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}

void text(HDC dc, std::wstring_view value, RECT rect, HFONT font, COLORREF color, UINT flags = DT_LEFT) {
    if (value.empty() || !RectVisible(dc, &rect)) return;
    const HGDIOBJ previous = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    DrawTextW(dc, value.data(), static_cast<int>(value.size()), &rect,
              flags | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
    SelectObject(dc, previous);
}

std::wstring input_value(HWND control) {
    wchar_t value[257]{};
    GetWindowTextW(control, value, static_cast<int>(std::size(value)));
    return value;
}

void set_enabled(HWND control, bool enabled) {
    if ((IsWindowEnabled(control) != FALSE) != enabled) EnableWindow(control, enabled);
}

void set_input_value(HWND control, double value, bool integral) {
    std::wstring text;
    if (integral) {
        text = std::to_wstring(static_cast<long long>(value));
    } else {
        char number[32]{};
        const auto formatted = std::to_chars(number, number + std::size(number), static_cast<float>(value));
        if (formatted.ec != std::errc{}) return;
        text.assign(number, formatted.ptr);
    }
    if (text != input_value(control)) SetWindowTextW(control, text.c_str());
}

std::optional<double> read_number(HWND control, bool integral) {
    const std::wstring input = input_value(control);
    wchar_t* tail = nullptr;
    const double value = std::wcstod(input.c_str(), &tail);
    if (tail == input.c_str()) return std::nullopt;
    while (*tail && std::iswspace(*tail)) ++tail;
    if (*tail != L'\0' || !std::isfinite(value) || (integral && std::trunc(value) != value)) return std::nullopt;
    return value;
}

bool normalize_input(HWND control, double min, double max, bool integral, double& value) {
    const auto number = read_number(control, integral);
    if (!number) return false;
    value = std::clamp(*number, min, max);
    set_input_value(control, value, integral);
    return true;
}

bool key_down(int key) {
    return (GetAsyncKeyState(key) & 0x8000) != 0;
}

bool edit_control(HWND window) {
    wchar_t class_name[8]{};
    return window && GetClassNameW(window, class_name, static_cast<int>(std::size(class_name))) > 0 &&
           _wcsicmp(class_name, L"Edit") == 0;
}

const wchar_t* mode_button_text(const Status& status, Language language) {
    return status.armed ? localized(language, L"退出修改模式", L"Disable Mods")
                        : localized(language, L"启用离线修改", L"Enable Offline Mods");
}

struct CatalogRow {
    std::wstring_view name_zh, name_en, category_zh, category_en;
    std::array<wchar_t, 9> id;
    std::wstring search_key;
    int category_index;
};

struct AppUpdate {
    std::optional<Result> result;
    std::optional<AttributeSnapshot> attributes;
    std::optional<CollectionProgress> collections;
    std::optional<std::uint64_t> collection_visit;
    bool attributes_sampled{};
    bool can_grant{};
    bool grant_pending{};
    item_timing::Time finished;
};

enum class AppWork { poll, feature, grant, attributes, close };
using AppOperation = std::function<Result(App&)>;

struct FeatureFeedback {
    HWND input{};
    bool integral = true;
    bool reset_attributes{};
};

struct AppTask {
    HWND window;
    std::packaged_task<AppUpdate()> run;
};

void CALLBACK run_app_task(PTP_CALLBACK_INSTANCE, void* context) {
    const std::unique_ptr<AppTask> task(static_cast<AppTask*>(context));
    task->run();
    PostMessageW(task->window, app_work_message, 0, 0);
}

struct GrantRequest {
    const Item* item;
    int quantity;
    item_timing::Time clicked;
};

struct ItemWheelScroll {
    int initial_top;
    int target_top;
    int last_top;
    int rows_per_notch;
    int rows_per_step;
};

struct Window {
    HINSTANCE instance;
    App& app;
    const std::vector<Item>& item_catalog;
    Language language = load_ui_language();
    HWND hwnd = nullptr;
    UINT dpi = USER_DEFAULT_SCREEN_DPI;
    HFONT regular = nullptr;
    HFONT small = nullptr;
    HFONT medium = nullptr;
    HFONT english_nav = nullptr;
    HFONT heading = nullptr;
    HBRUSH edit_background = nullptr;
    HBRUSH warning_background = nullptr;
    HICON brand = nullptr;
    std::array<HWND, std::size(pages)> nav{};
    std::array<HWND, std::size(features)> buttons{};
    std::array<HWND, std::tuple_size_v<HotkeyBindings>> hotkey_buttons{};
    std::array<HWND, attribute_count> attribute_inputs{};
    std::array<bool, std::size(features)> availability{};
    std::array<ToggleState, std::size(features)> toggle_states{};
    HotkeyBindings hotkeys = default_hotkeys();
    std::array<std::wstring, std::tuple_size_v<HotkeyBindings>> hotkey_labels;
    std::array<bool, std::tuple_size_v<HotkeyBindings>> keys{};
    HWND unlock = nullptr;
    HWND language_button = nullptr;
    HWND github_button = nullptr;
    HWND warning_label = nullptr;
    HWND hotkey_toggle = nullptr;
    HWND search = nullptr;
    HWND category = nullptr;
    HWND item_list = nullptr;
    HWND quantity = nullptr;
    HWND grant = nullptr;
    HWND item_receipt = nullptr;
    HWND item_previous_page = nullptr;
    HWND item_next_page = nullptr;
    HWND item_page_caption = nullptr;
    HWND souls = nullptr;
    HWND speed = nullptr;
    HWND apply_attributes_button = nullptr;
    std::array<HWND, collection_count> collection_groups{};
    HWND collection_filter = nullptr;
    HWND collection_list = nullptr;
    std::array<std::wstring, collection_count> collection_counts;
    std::optional<CollectionProgress> collection_progress;
    std::vector<std::size_t> collection_rows;
    std::size_t selected_collection{};
    bool collection_missing_only = true;
    std::uint64_t collection_visit{};
    ULONGLONG next_collection_sample{};
    HWND hot = nullptr;
    Page page = Page::combat;
    Status previous_status{};
    LocalizedText notice;
    LocalizedText item_receipt_message;
    const Item* receipt_item = nullptr;
    bool notice_ok = true;
    bool receipt_ok = true;
    bool hotkeys_enabled = true;
    bool hotkey_context_ready = false;
    UINT hotkey_interval{};
    std::optional<std::size_t> capturing_hotkey;
    bool category_open = false;
    bool confirming = false;
    bool filter_pending = false;
    bool refiltering = false;
    bool selection_update_queued = false;
    bool catalog_ready = false;
    std::vector<std::wstring> categories;
    std::vector<CatalogRow> catalog_rows;
    std::vector<std::size_t> filtered;
    std::vector<std::size_t> next_filtered;
    CatalogAccessibility item_accessibility;
    std::optional<std::size_t> selected_index;
    std::size_t item_page = 0;
    std::size_t native_item_count = 0;
    std::optional<std::size_t> queued_item_page;
    std::optional<ItemWheelScroll> item_wheel_scroll;
    UINT item_wheel_lines = 3;
    int item_wheel_remainder = 0;
    bool item_wheel_active = false;
    std::optional<int> queued_item_thumb;
    bool item_thumb_active = false;
    std::array<int, 3> item_columns{-1, -1, -1};
    std::future<AppUpdate> app_work;
    AppWork app_work_kind = AppWork::poll;
    FeatureFeedback feature_feedback;
    UINT status_interval{};
    std::deque<std::function<void()>> app_commands;
    std::optional<GrantRequest> grant_request;
    std::optional<AttributeSnapshot> attributes;
    std::optional<std::uint64_t> attribute_draft_generation;
    std::array<bool, attribute_count> attribute_dirty{};
    bool updating_attribute_inputs = false;
    bool attribute_submission_pending = false;
    bool can_grant = false;
    bool close_after_work = false;
    bool moving_or_sizing = false;
    bool layout_pending = false;
    std::optional<std::tuple<int, int, UINT, Page>> previous_layout;
    item_timing::Time first_items_open, filter_input, filter_applied;
    item_timing::Time grant_clicked, grant_feedback, receipt_published;
    ItemFilter painted_filter = ItemFilter::initial;
    bool items_opened = false;

    Window(HINSTANCE module, App& application) : instance(module), app(application), item_catalog(application.items()) {}

    ~Window() {
        if (app_work.valid()) app_work.wait();
        release_fonts();
        if (edit_background) DeleteObject(edit_background);
        if (warning_background) DeleteObject(warning_background);
        if (brand) DestroyIcon(brand);
    }

    const wchar_t* tr(const wchar_t* zh, const wchar_t* en) const { return localized(language, zh, en); }

    const wchar_t* title() const { return tr(L"黑暗之魂 III 修改器 - Beason", L"Dark Souls III Trainer - Beason"); }

    const wchar_t* button_text(int id) const {
        switch (id) {
        case unlock_id: return mode_button_text(previous_status, language);
        case item_previous_page_id: return tr(L"上一页", L"Previous");
        case item_next_page_id: return tr(L"下一页", L"Next");
        case language_id: return tr(L"English", L"中文");
        case github_id: return tr(L"GitHub ★ 求赞", L"★ Star on GitHub");
        case collection_filter_id: return collection_missing_only ? tr(L"显示全部", L"Show All")
                                                                    : tr(L"只看缺项", L"Missing Only");
        case apply_attributes_id: return tr(L"应用属性", L"Apply Attributes");
        case hotkey_toggle_id: return hotkeys_enabled ? tr(L"快捷键已启用", L"Hotkeys Enabled")
                                                       : tr(L"快捷键已暂停", L"Hotkeys Paused");
        default: return tr(L"添加选中物品", L"Add Selected Item");
        }
    }

    std::array<const wchar_t*, 3> item_column_names() const {
        return {tr(L"物品名称", L"Item Name"), tr(L"类别", L"Category"), tr(L"物品 ID", L"Item ID")};
    }

    int sx(int value) const { return MulDiv(value, static_cast<int>(dpi), USER_DEFAULT_SCREEN_DPI); }

    RECT bounds(int x, int y, int width, int height) const {
        return {sx(x), sx(y), sx(x + width), sx(y + height)};
    }

    int width() const {
        RECT rect{};
        GetClientRect(hwnd, &rect);
        return MulDiv(rect.right, USER_DEFAULT_SCREEN_DPI, static_cast<int>(dpi));
    }

    int height() const {
        RECT rect{};
        GetClientRect(hwnd, &rect);
        return MulDiv(rect.bottom, USER_DEFAULT_SCREEN_DPI, static_cast<int>(dpi));
    }

    void release_fonts() {
        for (HFONT font : {regular, small, medium, english_nav, heading}) {
            if (font) DeleteObject(font);
        }
    }

    HFONT make_font(int size, int weight) const {
        return CreateFontW(-sx(size), 0, 0, 0, weight, FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                           CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
    }

    void apply_fonts() {
        const std::array old_fonts{regular, small, medium, english_nav, heading};
        regular = make_font(15, FW_NORMAL);
        small = make_font(12, FW_NORMAL);
        medium = make_font(16, FW_SEMIBOLD);
        english_nav = make_font(14, FW_SEMIBOLD);
        heading = make_font(28, FW_SEMIBOLD);
        for (HWND control : {search, category, item_list, quantity, souls, speed, collection_list}) {
            SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(regular), TRUE);
        }
        for (HWND control : attribute_inputs)
            SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(regular), TRUE);
        SendMessageW(item_receipt, WM_SETFONT, reinterpret_cast<WPARAM>(small), TRUE);
        SendMessageW(item_page_caption, WM_SETFONT, reinterpret_cast<WPARAM>(small), TRUE);
        SendMessageW(warning_label, WM_SETFONT, reinterpret_cast<WPARAM>(small), TRUE);
        for (HFONT font : old_fonts) if (font) DeleteObject(font);
        if (brand) DestroyIcon(brand);
        brand = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(icon_resource), IMAGE_ICON,
                                            sx(42), sx(42), LR_DEFAULTCOLOR));
    }

    HWND create_control(const wchar_t* type, const wchar_t* name, DWORD style, int id, DWORD ex = 0) const {
        return CreateWindowExW(ex, type, name, WS_CHILD | style, 0, 0, 0, 0, hwnd,
                               reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)), instance, nullptr);
    }

    HWND create_button(const wchar_t* name, int id) const {
        HWND button = create_control(L"BUTTON", name, WS_TABSTOP | BS_OWNERDRAW | BS_NOTIFY, id);
        SetWindowSubclass(button, button_proc, static_cast<UINT_PTR>(id), reinterpret_cast<DWORD_PTR>(this));
        return button;
    }

    static LRESULT CALLBACK button_proc(HWND button, UINT message, WPARAM wparam, LPARAM lparam,
                                         UINT_PTR id, DWORD_PTR reference) {
        auto& window = *reinterpret_cast<Window*>(reference);
        const int control_id = static_cast<int>(id);
        if (control_id >= hotkey_bind_id && control_id < hotkey_toggle_id) {
            const auto index = static_cast<std::size_t>(control_id - hotkey_bind_id);
            if (message == WM_CONTEXTMENU) {
                window.hotkey_menu(index, lparam);
                return 0;
            }
            if (window.capturing_hotkey == index) {
                if (message == WM_KILLFOCUS) {
                    window.end_hotkey_capture();
                    window.report({true, {L"已取消改绑。", L"Shortcut change canceled."}});
                } else if (message == WM_GETDLGCODE && lparam) {
                    const auto& input = *reinterpret_cast<const MSG*>(lparam);
                    if ((input.message == WM_KEYDOWN || input.message == WM_SYSKEYDOWN) && input.wParam != VK_TAB)
                        return DLGC_WANTMESSAGE;
                } else if ((message == WM_KEYDOWN || message == WM_SYSKEYDOWN) && wparam != VK_TAB) {
                    window.capture_hotkey(index, static_cast<UINT>(wparam), lparam);
                    return 0;
                } else if (message == WM_CHAR || message == WM_SYSCHAR) {
                    return 0;
                }
            }
        }
        if (message == WM_LBUTTONDBLCLK && (button == window.item_previous_page || button == window.item_next_page))
            return DefSubclassProc(button, WM_LBUTTONDOWN, wparam, lparam);
        if (message == WM_MOUSEMOVE && window.hot != button) {
            if (window.hot) InvalidateRect(window.hot, nullptr, FALSE);
            window.hot = button;
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, button, 0};
            TrackMouseEvent(&track);
            InvalidateRect(button, nullptr, FALSE);
        } else if ((message == WM_MOUSELEAVE || message == WM_NCDESTROY) && window.hot == button) {
            window.hot = nullptr;
            InvalidateRect(button, nullptr, FALSE);
        }
        if (message == WM_NCDESTROY) RemoveWindowSubclass(button, button_proc, id);
        return DefSubclassProc(button, message, wparam, lparam);
    }

#ifdef DS3_ITEM_TIMING
    static LRESULT CALLBACK timing_paint(HWND control, UINT message, WPARAM wparam, LPARAM lparam,
                                        UINT_PTR id, DWORD_PTR reference) {
        if (message == WM_NCDESTROY) RemoveWindowSubclass(control, timing_paint, id);
        const LRESULT result = DefSubclassProc(control, message, wparam, lparam);
        if (message == WM_PAINT) {
            auto& window = *reinterpret_cast<Window*>(reference);
            if (control == window.item_list) window.list_painted();
            if (control == window.item_receipt) window.receipt_painted();
        }
        return result;
    }
#endif

    static LRESULT CALLBACK item_list_proc(HWND control, UINT message, WPARAM wparam, LPARAM lparam,
                                           UINT_PTR id, DWORD_PTR reference) {
        auto& window = *reinterpret_cast<Window*>(reference);
        switch (message) {
        case WM_GETOBJECT:
            if (static_cast<LONG>(lparam) == UiaRootObjectId) {
                if (window.item_accessibility.active()) return window.item_accessibility.object(wparam, lparam);
                if (window.item_accessibility.attach(control, window.hwnd, item_accessibility_message)) {
                    window.publish_accessible_items();
                    return window.item_accessibility.object(wparam, lparam);
                }
            }
            break;
        case WM_MOUSEWHEEL:
            if (window.scroll_items(wparam)) return 0;
            window.cancel_item_scroll();
            break;
        case WM_LBUTTONDOWN:
        case WM_LBUTTONDBLCLK:
        case WM_RBUTTONDOWN:
        case WM_NCLBUTTONDOWN:
        case WM_KEYDOWN:
        case WM_CANCELMODE:
            window.cancel_item_scroll();
            break;
        case WM_VSCROLL:
            if (window.track_item_thumb(wparam)) return 0;
            break;
        case WM_NCDESTROY:
            window.item_accessibility.detach();
            RemoveWindowSubclass(control, item_list_proc, id);
            break;
        }
        const LRESULT result = DefSubclassProc(control, message, wparam, lparam);
        if (message == WM_SETFOCUS || message == WM_KILLFOCUS || message == WM_SHOWWINDOW || message == WM_SIZE)
            window.publish_accessible_view();
        return result;
    }

    HWND create_edit(const wchar_t* initial, int id, int limit, DWORD style = 0) const {
        HWND control = create_control(L"EDIT", initial, WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL | style, id);
        SendMessageW(control, EM_SETLIMITTEXT, limit, 0);
        return control;
    }

    static LRESULT CALLBACK attribute_input_proc(HWND control, UINT message, WPARAM wparam, LPARAM lparam,
                                                 UINT_PTR id, DWORD_PTR reference) {
        if (message == WM_NCDESTROY) RemoveWindowSubclass(control, attribute_input_proc, id);
        if (wparam == VK_RETURN) {
            if (message == WM_GETDLGCODE && lparam)
                return DefSubclassProc(control, message, wparam, lparam) | DLGC_WANTMESSAGE;
            if (message == WM_KEYDOWN) {
                if (!(lparam & (1L << 30))) reinterpret_cast<Window*>(reference)->submit_attributes();
                return 0;
            }
            if (message == WM_CHAR) return 0;
        }
        return DefSubclassProc(control, message, wparam, lparam);
    }

    void create() {
        dpi = GetDpiForWindow(hwnd);
        edit_background = CreateSolidBrush(surface);
        warning_background = CreateSolidBrush(accent_surface);
        load_hotkeys(hotkeys);
        for (std::size_t i = 0; i < nav.size(); ++i)
            nav[i] = create_button(pages[i].nav.get(language), nav_id + static_cast<int>(i));
        for (std::size_t i = 0; i < buttons.size(); ++i) {
            const auto& feature = features[i];
            buttons[i] = create_button(feature.label.get(language), action_id + static_cast<int>(i));
            if (is_attribute(feature.action)) {
                const auto stat = attribute_index(feature.action);
                const HWND input = create_edit(L"", attribute_value_id + static_cast<int>(stat), numeric_input_limit, ES_CENTER);
                attribute_inputs[stat] = input;
                SetWindowSubclass(input, attribute_input_proc, 1, reinterpret_cast<DWORD_PTR>(this));
            }
            hotkey_buttons[i] = create_button(L"", hotkey_bind_id + static_cast<int>(i));
            EnableWindow(buttons[i], FALSE);
        }
        update_attribute_prompts();
        apply_attributes_button = create_button(button_text(apply_attributes_id), apply_attributes_id);
        set_enabled(apply_attributes_button, false);
        hotkey_buttons[pause_hotkey_index] = create_button(L"", hotkey_bind_id + static_cast<int>(pause_hotkey_index));
        hotkey_toggle = create_button(button_text(hotkey_toggle_id), hotkey_toggle_id);
        github_button = create_button(button_text(github_id), github_id);
        update_hotkey_labels();
        unlock = create_button(button_text(unlock_id), unlock_id);
        language_button = create_button(button_text(language_id), language_id);
        warning_label = create_control(L"STATIC", online_warning.get(language),
                                       SS_CENTERIMAGE | SS_NOPREFIX | SS_ENDELLIPSIS, online_warning_id);
        search = create_edit(L"", search_id, 120);
        update_search_prompt();
        category = create_control(L"COMBOBOX", L"", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, category_id);
        item_list = create_control(WC_LISTVIEWW, L"", WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL |
                                   LVS_OWNERDATA | LVS_SHOWSELALWAYS | LVS_NOCOLUMNHEADER, item_list_id);
        SetWindowSubclass(item_list, item_list_proc, 2, reinterpret_cast<DWORD_PTR>(this));
        update_item_wheel_settings();
        ListView_SetExtendedListViewStyle(item_list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
        ListView_SetBkColor(item_list, surface);
        ListView_SetTextBkColor(item_list, surface);
        ListView_SetTextColor(item_list, primary);
        const auto names = item_column_names();
        for (int i = 0; i < static_cast<int>(names.size()); ++i) {
            LVCOLUMNW column{};
            column.mask = LVCF_TEXT;
            column.pszText = const_cast<wchar_t*>(names[i]);
            ListView_InsertColumn(item_list, i, &column);
        }
        quantity = create_edit(L"1", quantity_id, numeric_input_limit, ES_CENTER);
        grant = create_button(button_text(grant_id), grant_id);
        item_receipt = create_control(L"STATIC", L"", SS_CENTERIMAGE | SS_ENDELLIPSIS | SS_NOPREFIX, item_receipt_id);
        item_previous_page = create_button(button_text(item_previous_page_id), item_previous_page_id);
        item_next_page = create_button(button_text(item_next_page_id), item_next_page_id);
        item_page_caption = create_control(L"STATIC", L"", SS_CENTER | SS_CENTERIMAGE, item_page_caption_id);
        for (std::size_t i = 0; i < collection_groups.size(); ++i)
            collection_groups[i] = create_button(L"", collection_group_id + static_cast<int>(i));
        collection_filter = create_button(button_text(collection_filter_id), collection_filter_id);
        collection_list = create_control(WC_LISTVIEWW, L"", WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL |
                                         LVS_OWNERDATA | LVS_SHOWSELALWAYS | LVS_NOCOLUMNHEADER, collection_list_id);
        ListView_SetExtendedListViewStyle(collection_list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
        ListView_SetBkColor(collection_list, surface);
        ListView_SetTextBkColor(collection_list, surface);
        ListView_SetTextColor(collection_list, primary);
        for (int i = 0; i < 2; ++i) {
            LVCOLUMNW column{};
            column.mask = LVCF_SUBITEM;
            column.iSubItem = i;
            ListView_InsertColumn(collection_list, i, &column);
        }
        update_collection_view(true);
#ifdef DS3_ITEM_TIMING
        if (item_timing::samples().enabled) {
            SetWindowSubclass(item_list, timing_paint, 1, reinterpret_cast<DWORD_PTR>(this));
            SetWindowSubclass(item_receipt, timing_paint, 1, reinterpret_cast<DWORD_PTR>(this));
        }
#endif
        souls = create_edit(L"100000", souls_id, numeric_input_limit, ES_CENTER);
        speed = create_edit(L"2.5", speed_id, numeric_input_limit, ES_CENTER);
        apply_fonts();
        layout();
        update_catalog();
        sync_app_view(app.can_grant());
        update_status_timer();
        update_hotkey_timer();
        start_app_task();
    }

    void layout() {
        const int w = width();
        const int h = height();
        if (w < 780 || h < 500) return;
        const auto stamp = std::tuple{w, h, dpi, page};
        if (previous_layout == stamp) return;
        previous_layout = stamp;
        cancel_item_scroll();

        struct Position {
            HWND control;
            int x, y, w, h;
            UINT flags;
        };
        std::vector<Position> positions;
        positions.reserve(buttons.size() + hotkey_buttons.size() + nav.size() + attribute_inputs.size() +
                          collection_groups.size() + 17);
        const auto move = [&](HWND control, int x, int y, int width, int height, bool visible = true,
                              bool position_while_hidden = false) {
            const bool shown = (GetWindowLongPtrW(control, GWL_STYLE) & WS_VISIBLE) != 0;
            if (!shown && !visible && !position_while_hidden) return;
            UINT flags = SWP_NOZORDER | SWP_NOACTIVATE;
            if (!visible && shown) flags |= SWP_HIDEWINDOW;
            if (!visible && !position_while_hidden) flags |= SWP_NOMOVE | SWP_NOSIZE;
            if (visible && !shown) flags |= SWP_SHOWWINDOW;
            positions.push_back({control, sx(x), sx(y), sx(width), sx(height), flags});
        };
        const int content = rail_width + 26;
        const int column_w = (w - content - 26 - 16) / 2;
        const int hotkey_width = std::clamp(column_w / 3, 90, 112);
        for (std::size_t i = 0; i < nav.size(); ++i) move(nav[i], 14, 148 + static_cast<int>(i) * 52, rail_width - 28, 44);
        move(github_button, 14, h - 111, rail_width - 28, 32);
        move(hotkey_buttons[pause_hotkey_index], 14, h - 69, rail_width - 28, 25);
        move(hotkey_toggle, 14, h - 41, rail_width - 28, 24);
        const int mode_left = w - 26 - mode_button_width;
        move(unlock, mode_left, 28, mode_button_width, 38);
        move(language_button, mode_left - header_button_gap - language_button_width, 28, language_button_width, 38);
        move(warning_label, content + 10, 101, w - content - 44, 24);
        for (std::size_t i = 0; i < buttons.size(); ++i) {
            const Feature& feature = features[i];
            const int x = content + feature.column * (column_w + 16);
            const int y = 192 + feature.row * 55;
            const bool stat_input = is_attribute(feature.action);
            const bool has_input = stat_input || feature.action == Action::souls_add || feature.action == Action::speed;
            const bool visible = page == feature.page;
            const int hotkey_x = x + column_w - hotkey_width;
            move(buttons[i], x, y, column_w - hotkey_width - 6, 48, visible);
            move(hotkey_buttons[i], hotkey_x, y + (has_input ? 25 : 11), hotkey_width, has_input ? 23 : 26, visible);
            if (feature.action == Action::souls_add) move(souls, hotkey_x, y, hotkey_width, 22, visible);
            if (feature.action == Action::speed) move(speed, hotkey_x, y, hotkey_width, 22, visible);
            if (stat_input) move(attribute_inputs[attribute_index(feature.action)], hotkey_x, y, hotkey_width, 22, visible);
        }
        move(apply_attributes_button, w - 190, 477, 164, 35, page == Page::stats);
        const bool items_page = page == Page::items;
        const int item_width = w - content - 26;
        move(search, content, 151, item_width - 190, 31, items_page);
        move(category, w - 204, 151, 178, 242, items_page);
        const bool pager = items_page && item_page_count() > 1;
        move(item_previous_page, w - 244, 184, 62, 25, pager, items_page);
        move(item_page_caption, w - 176, 184, 82, 25, pager, items_page);
        move(item_next_page, w - 88, 184, 62, 25, pager, items_page);
        move(item_list, content, 240, item_width, std::max(110, h - 364), items_page);
        move(quantity, w - 234, h - 110, 54, 29, items_page);
        move(grant, w - 171, h - 114, 145, 37, items_page);
        move(item_receipt, content, h - 72, item_width, 22,
             items_page && GetWindowTextLengthW(item_receipt) > 0, items_page);
        const bool collections_page = page == Page::collections;
        const int detail_left = content + collection_sidebar_width + collection_gap;
        const int detail_width = w - detail_left - 26;
        for (std::size_t i = 0; i < collection_groups.size(); ++i)
            move(collection_groups[i], content, 183 + static_cast<int>(i) * 46, collection_sidebar_width, 40,
                 collections_page);
        move(collection_filter, w - 146, 145, 120, 29, collections_page);
        move(collection_list, detail_left, 211, detail_width, h - 291, collections_page);

        HDWP batch = BeginDeferWindowPos(static_cast<int>(positions.size()));
        for (const auto& pos : positions) {
            if (!batch) break;
            batch = DeferWindowPos(batch, pos.control, nullptr, pos.x, pos.y, pos.w, pos.h, pos.flags);
        }
        if (!batch || !EndDeferWindowPos(batch)) {
            for (const auto& pos : positions)
                SetWindowPos(pos.control, nullptr, pos.x, pos.y, pos.w, pos.h, pos.flags);
        }

        if (items_page) {
            const std::array widths{sx(item_width - 234), sx(105), sx(106)};
            for (int i = 0; i < static_cast<int>(widths.size()); ++i) {
                if (widths[i] == item_columns[i]) continue;
                ListView_SetColumnWidth(item_list, i, widths[i]);
                item_columns[i] = widths[i];
            }
        }
        if (collections_page) {
            const int name_width = sx(detail_width - collection_status_width) - GetSystemMetricsForDpi(SM_CXVSCROLL, dpi);
            ListView_SetColumnWidth(collection_list, 0, name_width);
            ListView_SetColumnWidth(collection_list, 1, sx(collection_status_width) - 4);
        }
        publish_accessible_view();
        InvalidateRect(hwnd, nullptr, FALSE);
    }

    void request_layout() {
        if (!moving_or_sizing) {
            layout();
        } else if (!layout_pending) {
            layout_pending = SetTimer(hwnd, layout_timer, ui_frame_ms, nullptr) != 0;
            if (!layout_pending) layout();
        }
    }

    void apply_pending_layout() {
        if (!layout_pending) return;
        layout_pending = false;
        KillTimer(hwnd, layout_timer);
        layout();
    }

    void begin_move_or_size() {
        moving_or_sizing = true;
        cancel_item_scroll();
        if (filter_pending) KillTimer(hwnd, item_filter_timer);
        if (queued_item_page) KillTimer(hwnd, item_page_timer);
    }

    void end_move_or_size() {
        moving_or_sizing = false;
        apply_pending_layout();
        if (filter_pending) filter_items(ItemFilter::search, filter_input);
        else apply_item_page();
        read_hotkeys(false);
    }

    void paint(HDC dc) const {
        const int w = width();
        const int h = height();
        const int content = rail_width + 26;
        fill(dc, bounds(0, 0, w + 2, h + 2), canvas);
        fill(dc, bounds(0, 0, rail_width, h + 2), rail);
        fill(dc, bounds(rail_width - 1, 0, 1, h + 2), line_color);
        const RECT icon = bounds(19, 26, 42, 42);
        if (brand && RectVisible(dc, &icon))
            DrawIconEx(dc, icon.left, icon.top, brand, icon.right - icon.left, icon.bottom - icon.top, 0, nullptr, DI_NORMAL);
        text(dc, tr(L"黑暗之魂 III", L"Dark Souls III"), bounds(71, 24, 129, 27), medium, primary);
        text(dc, tr(L"离线修改器", L"Offline Trainer"), bounds(71, 51, 129, 23), small, secondary);
        fill(dc, bounds(18, 101, rail_width - 36, 1), line_color);
        const PageInfo& info = pages[static_cast<unsigned>(page)];
        const int heading_width = w - content - 38 - mode_button_width - header_button_gap - language_button_width;
        text(dc, info.nav.get(language), bounds(content, 30, heading_width, 37), heading, primary);
        text(dc, info.description.get(language), bounds(content, 76, w - content - 48, 24), regular, secondary);
        fill(dc, bounds(content, 100, w - content - 26, 26), accent_surface);
        fill(dc, bounds(content, 100, 3, 26), accent);
        fill(dc, bounds(content, 130, w - content - 26, 1), line_color);
        fill(dc, bounds(content, h - 47, w - content - 26, 1), line_color);
        const COLORREF mode_color = previous_status.writable ? live : previous_status.armed ? accent : muted;
        fill(dc, bounds(content, h - 28, 6, 6), mode_color);
        const std::wstring& status = (notice.empty() ? previous_status.message : notice).get(language);
        const COLORREF status_color = notice.empty() || notice_ok ? secondary : accent;
        text(dc, status, bounds(content + 15, h - 40, w - content - 41, 30), small, status_color);

        if (page == Page::items) {
            const std::wstring count = std::to_wstring(filtered.size()) +
                tr(L" 项", filtered.size() == 1 ? L" item" : L" items");
            text(dc, count, bounds(content, 184, 175, 27), small, secondary);
            const int column_w = w - content - 260;
            const RECT header = bounds(content, 214, w - content - 26, 26);
            fill(dc, header, rail);
            stroke(dc, header, line_color);
            const auto names = item_column_names();
            text(dc, names[0], bounds(content + 6, 214, column_w - 5, 26), small, secondary);
            text(dc, names[1], bounds(content + column_w + 6, 214, 100, 26), small, secondary);
            text(dc, names[2], bounds(content + column_w + 111, 214, 101, 26), small, secondary);
            const Item* item = selected_item();
            const std::wstring_view selection = item ? display_name(*item, language)
                                                     : tr(L"选择一件物品", L"Select an item");
            text(dc, selection, bounds(content, h - 112, w - content - 307, 33), regular, item ? primary : muted);
            text(dc, tr(L"数量", L"Qty"), bounds(w - 279, h - 112, 38, 33), small, secondary);
        } else if (page == Page::collections) {
            const int detail_left = content + collection_sidebar_width + collection_gap;
            const int detail_width = w - detail_left - 26;
            text(dc, tr(L"成就进度", L"Achievement Progress"), bounds(content, 144, collection_sidebar_width, 30),
                 medium, accent);
            const auto& obtained = collection_result(selected_collection);
            const bool complete = obtained && obtained->count() == collections[selected_collection].entries.size();
            const wchar_t* heading_text = complete ? tr(L"已集齐", L"Complete")
                                        : obtained && collection_missing_only ? tr(L"尚未收集", L"Missing")
                                        : tr(L"收集清单", L"Checklist");
            text(dc, heading_text, bounds(detail_left, 144, detail_width - 128, 30), medium, complete ? live : accent);
            const RECT header = bounds(detail_left, 183, detail_width, 28);
            fill(dc, header, rail);
            stroke(dc, header, line_color);
            const int scrollbar = MulDiv(GetSystemMetricsForDpi(SM_CXVSCROLL, dpi), USER_DEFAULT_SCREEN_DPI, dpi);
            text(dc, tr(L"名称", L"Name"), bounds(detail_left + 6, 183, detail_width - collection_status_width - 20, 28),
                 small, secondary);
            text(dc, tr(L"状态", L"Status"), bounds(w - 25 - collection_status_width - scrollbar, 183, collection_status_width, 28),
                 small, secondary);
            text(dc, collection_note(), bounds(content, h - 78, w - content - 26, 26), small, secondary);
        } else {
            const int column_w = (w - content - 26 - 16) / 2;
            text(dc, info.first_column.get(language), bounds(content, 145, column_w, 35), medium, accent);
            text(dc, info.second_column.get(language), bounds(content + column_w + 16, 145, column_w, 35), medium, accent);
            if (page == Page::stats) {
                const std::wstring level = tr(L"当前等级  ", L"Current Level  ") +
                    (attributes ? std::to_wstring(attributes->level) : std::wstring(L"—"));
                text(dc, level, bounds(content, 477, column_w, 35), regular, secondary);
            }
        }
    }

    bool draw_button(const DRAWITEMSTRUCT& draw) const {
        if (draw.CtlType != ODT_BUTTON) return false;
        HDC dc = draw.hDC;
        RECT rect = draw.rcItem;
        const int id = static_cast<int>(draw.CtlID);
        const bool disabled = (draw.itemState & ODS_DISABLED) != 0;
        const bool hovered = draw.hwndItem == hot && !disabled;
        const bool pressed = (draw.itemState & ODS_SELECTED) != 0;
        if (id >= nav_id && id < nav_id + static_cast<int>(nav.size())) {
            const int index = id - nav_id;
            const bool selected = static_cast<int>(page) == index;
            fill(dc, rect, selected ? accent_surface : hovered ? surface_hover : rail);
            if (selected) fill(dc, {rect.left, rect.top, rect.left + sx(3), rect.bottom}, accent);
            text(dc, pages[index].nav.get(language), {rect.left + sx(12), rect.top, rect.right - sx(6), rect.bottom},
                 language == Language::en ? english_nav : medium, selected ? accent : primary);
        } else if (id >= collection_group_id && id < collection_group_id + static_cast<int>(collection_groups.size())) {
            const auto group = static_cast<std::size_t>(id - collection_group_id);
            const bool selected = group == selected_collection;
            const auto& obtained = collection_result(group);
            const bool complete = obtained && obtained->count() == collections[group].entries.size();
            fill(dc, rect, selected ? accent_surface : hovered || pressed ? surface_hover : surface);
            stroke(dc, rect, selected ? accent : line_color);
            text(dc, collections[group].title.get(language), {rect.left + sx(10), rect.top, rect.right - sx(65), rect.bottom},
                 language == Language::en ? english_nav : regular, selected ? accent : primary);
            text(dc, collection_counts[group], {rect.right - sx(65), rect.top, rect.right - sx(9), rect.bottom},
                 small, complete ? live : !obtained ? muted : secondary, DT_RIGHT);
        } else if (id >= action_id && id < action_id + static_cast<int>(buttons.size())) {
            const auto index = static_cast<std::size_t>(id - action_id);
            const Feature& feature = features[index];
            const bool enabled = toggle_states[index] == ToggleState::applied;
            const bool preset = toggle_states[index] == ToggleState::preset;
            const bool waiting = preset || toggle_states[index] == ToggleState::waiting;
            fill(dc, rect, enabled ? accent_surface : hovered || pressed ? surface_hover : surface);
            stroke(dc, rect, enabled ? accent : line_color);
            const int right = rect.right - sx(feature.toggle ? 51 : 36);
            text(dc, feature.label.get(language), {rect.left + sx(12), rect.top + sx(4), right,
                                    waiting ? rect.top + sx(27) : rect.bottom - sx(4)},
                 regular, disabled ? secondary : primary);
            if (waiting)
                text(dc, preset ? tr(L"待启用", L"Enable mods to apply") : tr(L"等待载入", L"Waiting to apply"),
                     {rect.left + sx(12), rect.top + sx(25), right, rect.bottom - sx(4)},
                     small, accent);
            if (feature.toggle) {
                const int x = rect.right - sx(42);
                const int y = rect.top + sx(16);
                const RECT track{x, y, x + sx(30), y + sx(15)};
                fill(dc, track, enabled ? accent : line_color);
                if (waiting) stroke(dc, track, accent);
                const int knob_x = x + sx(enabled ? 17 : waiting ? 10 : 3);
                fill(dc, {knob_x, y + sx(3), knob_x + sx(10), y + sx(12)},
                     enabled ? accent_surface : waiting ? accent : muted);
            } else {
                text(dc, L"›", {right, rect.top, rect.right - sx(9), rect.bottom},
                     heading, disabled ? muted : accent, DT_CENTER);
            }
        } else if (id >= hotkey_bind_id && id <= hotkey_toggle_id) {
            bool highlighted = hotkeys_enabled;
            std::wstring_view label = button_text(hotkey_toggle_id);
            if (id != hotkey_toggle_id) {
                const auto index = static_cast<std::size_t>(id - hotkey_bind_id);
                highlighted = capturing_hotkey == index;
                label = highlighted ? std::wstring_view(hotkey_capture_text.get(language))
                                    : std::wstring_view(hotkey_labels[index]);
            }
            fill(dc, rect, highlighted ? accent_surface : hovered || pressed ? surface_hover : rail);
            stroke(dc, rect, highlighted ? accent : line_color);
            text(dc, label, {rect.left + sx(5), rect.top, rect.right - sx(5), rect.bottom},
                 small, highlighted ? accent : secondary, DT_CENTER);
        } else {
            const wchar_t* label = button_text(id);
            fill(dc, rect, disabled ? surface : hovered || pressed ? accent : accent_surface);
            stroke(dc, rect, disabled ? line_color : accent);
            const bool pager = id == item_previous_page_id || id == item_next_page_id;
            text(dc, label, rect, pager && language == Language::en ? small : regular,
                 disabled ? muted : hovered || pressed ? canvas : accent, DT_CENTER);
        }
        if ((draw.itemState & ODS_FOCUS) != 0) {
            InflateRect(&rect, -sx(3), -sx(3));
            DrawFocusRect(dc, &rect);
        }
        return true;
    }

    const CollectionEntries* collection_result(std::size_t group) const {
        if (!collection_progress || !collection_progress->obtained[group]) return nullptr;
        return &*collection_progress->obtained[group];
    }

    const wchar_t* collection_note() const {
        if (!collection_progress)
            return tr(L"载入游戏角色后可查看缺项。", L"Load a character to identify missing entries.");
        if (!collection_result(selected_collection))
            return tr(L"该项数据暂未读到，正在重试。", L"This collection could not be read. Retrying shortly.");
        if (selected_collection == collection_index(Collection::infusions))
            return tr(L"按铁匠处完成的质变记录统计。", L"Uses completed infusions recorded by the game.");
        if (selected_collection == collection_index(Collection::gestures))
            return tr(L"按当前角色已解锁的动作统计。", L"Uses the current character's unlocked gestures.");
        return tr(L"按当前角色的随身背包与库存箱统计。", L"Counts the current character's inventory and storage box.");
    }

    void update_collection_view(bool reset_rows = false) {
        for (std::size_t i = 0; i < collections.size(); ++i) {
            const auto& definition = collections[i];
            const auto* obtained = collection_result(i);
            std::wstring count = obtained ? std::to_wstring(obtained->count()) : L"—";
            count += L" / " + std::to_wstring(definition.entries.size());
            if (reset_rows || collection_counts[i] != count) {
                collection_counts[i] = std::move(count);
                const std::wstring caption = std::wstring(definition.title.get(language)) + L"  " + collection_counts[i];
                SetWindowTextW(collection_groups[i], caption.c_str());
                InvalidateRect(collection_groups[i], nullptr, FALSE);
            }
        }

        const auto* obtained = collection_result(selected_collection);
        set_enabled(collection_filter, obtained != nullptr);
        std::vector<std::size_t> rows;
        const auto size = collections[selected_collection].entries.size();
        rows.reserve(size);
        for (std::size_t i = 0; i < size; ++i)
            if (!collection_missing_only || !obtained || !obtained->test(i)) rows.push_back(i);
        const auto old_size = collection_rows.size();
        collection_rows = std::move(rows);
        if (old_size != collection_rows.size()) {
            ListView_SetItemCountEx(collection_list, static_cast<int>(collection_rows.size()),
                                    LVSICF_NOINVALIDATEALL | LVSICF_NOSCROLL);
        }
        if (reset_rows && !collection_rows.empty()) {
            ListView_SetItemState(collection_list, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
            ListView_EnsureVisible(collection_list, 0, FALSE);
        }
        if (page == Page::collections) {
            InvalidateRect(collection_list, nullptr, FALSE);
            const RECT heading_area = bounds(rail_width + 26 + collection_sidebar_width + collection_gap, 144,
                                             width() - rail_width - collection_sidebar_width - collection_gap - 52, 33);
            const RECT note = bounds(rail_width + 26, height() - 78, width() - rail_width - 52, 26);
            InvalidateRect(hwnd, &heading_area, FALSE);
            InvalidateRect(hwnd, &note, FALSE);
        }
    }

    static std::wstring_view display_name(const Item& item, Language language) {
        const auto& name = language == Language::en ? item.name_en : item.name_zh;
        const auto& alternate = language == Language::en ? item.name_zh : item.name_en;
        return name.empty() ? alternate : name;
    }

    std::optional<std::size_t> catalog_index(int row) const {
        if (row < 0 || static_cast<std::size_t>(row) >= catalog_page_size) return {};
        const std::size_t position = item_page * catalog_page_size + static_cast<std::size_t>(row);
        if (position >= filtered.size()) return {};
        return filtered[position];
    }

    std::size_t item_page_count() const {
        return std::max<std::size_t>(1, (filtered.size() + catalog_page_size - 1) / catalog_page_size);
    }

    const Item* selected_item() const {
        return selected_index ? &item_catalog[*selected_index] : nullptr;
    }

    void invalidate_status() const {
        const RECT area = bounds(rail_width + 26, height() - 41, width() - rail_width - 52, 41);
        InvalidateRect(hwnd, &area, FALSE);
    }

    void invalidate_selection() const {
        const RECT area = bounds(rail_width + 26, height() - 112, width() - rail_width - 333, 33);
        InvalidateRect(hwnd, &area, FALSE);
    }

    void update_grant() {
        if (page != Page::items) return;
        const Item* item = selected_item();
        const bool selection_current = !filter_pending && !queued_item_page && item;
        set_enabled(quantity, selection_current && item_accepts_quantity(item->id));
        set_enabled(grant, selection_current && (can_grant || !previous_status.writable) && !grant_request &&
                           !close_after_work);
    }

    void update_selection() {
        selection_update_queued = false;
        if (filter_pending || refiltering || queued_item_page) return;
        const auto index = catalog_index(ListView_GetNextItem(item_list, -1, LVNI_SELECTED));
        if (index == selected_index) return;
        selected_index = index;
        const Item* item = selected_item();
        if (item && !item_accepts_quantity(item->id)) set_input_value(quantity, 1, true);
        update_grant();
        invalidate_selection();
    }

    void clear_item_selection() {
        const int selected_row = ListView_GetNextItem(item_list, -1, LVNI_SELECTED);
        const int focused_row = ListView_GetNextItem(item_list, -1, LVNI_FOCUSED);
        if (selected_row >= 0) ListView_SetItemState(item_list, selected_row, 0, LVIS_SELECTED | LVIS_FOCUSED);
        if (focused_row >= 0 && focused_row != selected_row)
            ListView_SetItemState(item_list, focused_row, 0, LVIS_FOCUSED);
        if (selected_index) {
            selected_index.reset();
            invalidate_selection();
        }
    }

    void update_item_page_buttons() {
        const auto target = queued_item_page.value_or(item_page);
        set_enabled(item_previous_page, !filter_pending && target > 0);
        set_enabled(item_next_page, !filter_pending && target + 1 < item_page_count());
    }

    void update_item_pager() {
        const auto pages = item_page_count();
        const std::wstring label = std::to_wstring(item_page + 1) + L" / " + std::to_wstring(pages);
        if (input_value(item_page_caption) != label) SetWindowTextW(item_page_caption, label.c_str());
        update_item_page_buttons();
        const bool visible = page == Page::items && pages > 1;
        for (HWND control : {item_previous_page, item_page_caption, item_next_page}) {
            if ((GetWindowLongPtrW(control, GWL_STYLE) & WS_VISIBLE) != (visible ? WS_VISIBLE : 0))
                ShowWindow(control, visible ? SW_SHOWNA : SW_HIDE);
        }
    }

    void update_item_wheel_settings() {
        UINT lines = 0;
        if (SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0) && lines != item_wheel_lines) {
            cancel_item_wheel();
            item_wheel_lines = lines;
        }
    }

    void cancel_item_wheel() {
        if (std::exchange(item_wheel_active, false)) KillTimer(hwnd, item_wheel_timer);
        item_wheel_scroll.reset();
        item_wheel_remainder = 0;
    }

    void cancel_item_thumb() {
        if (std::exchange(item_thumb_active, false)) KillTimer(hwnd, item_thumb_timer);
        queued_item_thumb.reset();
    }

    void cancel_item_scroll() {
        cancel_item_wheel();
        cancel_item_thumb();
    }

    void scroll_item_rows(int top, int target) const {
        RECT row{};
        if (top >= 0 && top != target && ListView_GetItemRect(item_list, top, &row, LVIR_BOUNDS))
            ListView_Scroll(item_list, 0, (target - top) * (row.bottom - row.top));
    }

    void apply_item_thumb() {
        if (const auto target = std::exchange(queued_item_thumb, std::nullopt))
            scroll_item_rows(ListView_GetTopIndex(item_list), *target);
        else
            cancel_item_thumb();
    }

    bool track_item_thumb(WPARAM wparam) {
        cancel_item_wheel();
        const auto command = LOWORD(wparam);
        if (command == SB_ENDSCROLL) apply_item_thumb();
        if (command != SB_THUMBTRACK && command != SB_THUMBPOSITION) {
            cancel_item_thumb();
            return false;
        }
        if (page != Page::items || filter_pending || refiltering || queued_item_page || moving_or_sizing ||
            category_open || !native_item_count) {
            cancel_item_thumb();
            return true;
        }
        // A page fits inside WM_VSCROLL's 16-bit thumb position.
        const int target = std::min<int>(HIWORD(wparam), static_cast<int>(native_item_count) - 1);
        if (command == SB_THUMBPOSITION) {
            cancel_item_thumb();
            scroll_item_rows(ListView_GetTopIndex(item_list), target);
        } else {
            queued_item_thumb = target;
            if (!item_thumb_active) {
                item_thumb_active = SetTimer(hwnd, item_thumb_timer, drag_frame_ms, nullptr) != 0;
                apply_item_thumb();
            }
        }
        return true;
    }

    void apply_item_wheel_scroll() {
        const auto scroll = std::exchange(item_wheel_scroll, std::nullopt);
        if (!scroll) {
            if (std::exchange(item_wheel_active, false)) KillTimer(hwnd, item_wheel_timer);
            return;
        }
        const int top = ListView_GetTopIndex(item_list);
        if (top == scroll->initial_top) scroll_item_rows(top, scroll->target_top);
    }

    bool scroll_items(WPARAM wparam) {
        if (page != Page::items || (GET_KEYSTATE_WPARAM(wparam) & (MK_CONTROL | MK_SHIFT))) return false;
        if (filter_pending || refiltering || queued_item_page || category_open || moving_or_sizing ||
            !item_wheel_lines || !native_item_count) return true;
        cancel_item_thumb();

        if (!item_wheel_scroll) {
            SCROLLINFO bar{};
            bar.cbSize = sizeof(bar);
            bar.fMask = SIF_PAGE | SIF_RANGE | SIF_POS;
            if (!GetScrollInfo(item_list, SB_VERT, &bar) || bar.nPage == 0) return true;
            const int visible = std::min(static_cast<int>(bar.nPage), static_cast<int>(native_item_count));
            const int last_top = std::max(0, bar.nMax - visible + 1);
            const bool page_scroll = item_wheel_lines == WHEEL_PAGESCROLL;
            const int lines = page_scroll ? 1 : static_cast<int>(std::min(item_wheel_lines, static_cast<UINT>(visible)));
            item_wheel_scroll = ItemWheelScroll{bar.nPos, bar.nPos, last_top, lines, page_scroll ? visible : 1};
        }

        // Preserve partial wheel ticks and combine rapid input into one native move per frame.
        auto& scroll = *item_wheel_scroll;
        const int units = item_wheel_remainder - GET_WHEEL_DELTA_WPARAM(wparam) * scroll.rows_per_notch;
        item_wheel_remainder = units % WHEEL_DELTA;
        const int target = std::clamp(scroll.target_top + units / WHEEL_DELTA * scroll.rows_per_step, 0, scroll.last_top);
        if (target == scroll.target_top) {
            if (!item_wheel_active) item_wheel_scroll.reset();
            return true;
        }
        scroll.target_top = target;
        if (!item_wheel_active) {
            item_wheel_active = SetTimer(hwnd, item_wheel_timer, ui_frame_ms, nullptr) != 0;
            apply_item_wheel_scroll();
        }
        return true;
    }

    void replace_item_rows() {
        cancel_item_scroll();
        // Bound the native list as well as its accessibility tree; filtering still sees every item.
        const std::size_t count = std::min(catalog_page_size, filtered.size() - item_page * catalog_page_size);
        if (count != native_item_count) {
            ListView_SetItemCountEx(item_list, static_cast<int>(count), LVSICF_NOINVALIDATEALL | LVSICF_NOSCROLL);
            native_item_count = count;
        } else if (count) {
            NotifyWinEvent(EVENT_OBJECT_REORDER, item_list, OBJID_CLIENT, CHILDID_SELF);
        }
        if (count && ListView_GetTopIndex(item_list) > 0) ListView_EnsureVisible(item_list, 0, FALSE);
        publish_accessible_items();
    }

    bool item_list_interactive() const {
        return page == Page::items && !filter_pending && !refiltering && !queued_item_page && !category_open;
    }

    CatalogAccessibleView accessible_view() const {
        RECT client{}, row{};
        const auto top = std::max(0, ListView_GetTopIndex(item_list));
        GetClientRect(item_list, &client);
        if (native_item_count) ListView_GetItemRect(item_list, top, &row, LVIR_BOUNDS);
        return {client.right, client.bottom, top, row.bottom - row.top,
            ListView_GetCountPerPage(item_list), ListView_GetNextItem(item_list, -1, LVNI_SELECTED),
            ListView_GetNextItem(item_list, -1, LVNI_FOCUSED), IsWindowVisible(item_list) != FALSE,
            item_list_interactive(), GetFocus() == item_list};
    }

    void publish_accessible_view() {
        if (item_accessibility.active()) item_accessibility.publish_view(accessible_view());
    }

    void publish_accessible_items() {
        if (!item_accessibility.active()) return;
        std::vector<CatalogAccessibleRow> page_rows;
        page_rows.reserve(native_item_count);
        for (std::size_t i = 0; i < native_item_count; ++i) {
            const auto index = catalog_index(static_cast<int>(i));
            if (!index) break;
            const auto& row = catalog_rows[*index];
            page_rows.push_back({std::wstring(language == Language::en ? row.name_en : row.name_zh),
                                 std::wstring(language == Language::en ? row.category_en : row.category_zh), row.id.data()});
        }
        item_accessibility.publish_rows(tr(L"物品列表", L"Items"), std::move(page_rows), accessible_view());
    }

    void accessible_item_action(WPARAM revision, LPARAM command) {
        if (!item_list_interactive() || !item_accessibility.matches(revision)) return;
        const auto action = static_cast<CatalogAccessibleAction>(HIWORD(command));
        if (action == CatalogAccessibleAction::focus_list) {
            SetFocus(item_list);
            return;
        }
        const int row = LOWORD(command);
        if (!catalog_index(row)) return;
        cancel_item_scroll();
        switch (action) {
        case CatalogAccessibleAction::focus_row:
            ListView_EnsureVisible(item_list, row, FALSE);
            ListView_SetItemState(item_list, row, LVIS_FOCUSED, LVIS_FOCUSED);
            SetFocus(item_list);
            break;
        case CatalogAccessibleAction::select_row:
            ListView_EnsureVisible(item_list, row, FALSE);
            ListView_SetItemState(item_list, row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
            break;
        case CatalogAccessibleAction::clear_selection:
            ListView_SetItemState(item_list, row, 0, LVIS_SELECTED);
            break;
        case CatalogAccessibleAction::reveal_row:
            ListView_EnsureVisible(item_list, row, FALSE);
            break;
        case CatalogAccessibleAction::scroll_to:
            scroll_item_rows(ListView_GetTopIndex(item_list), row);
            break;
        default: return;
        }
        publish_accessible_view();
    }

    void cancel_item_page() {
        if (!queued_item_page) return;
        KillTimer(hwnd, item_page_timer);
        queued_item_page.reset();
    }

    void apply_item_page() {
        if (!queued_item_page) return;
        const auto target = *queued_item_page;
        cancel_item_page();
        refiltering = true;
        clear_item_selection();
        if (item_page != target) {
            item_page = target;
            replace_item_rows();
            InvalidateRect(item_list, nullptr, FALSE);
        }
        refiltering = false;
        publish_accessible_view();
        update_item_pager();
        update_grant();
    }

    void navigate_item_page(bool forward) {
        if (page != Page::items || filter_pending || refiltering) return;
        const auto target = queued_item_page.value_or(item_page);
        if (forward ? target + 1 >= item_page_count() : target == 0) return;
        cancel_item_scroll();
        const bool already_queued = queued_item_page.has_value();
        queued_item_page = forward ? target + 1 : target - 1;
        update_item_page_buttons();
        if (already_queued) return;
        clear_item_selection();
        publish_accessible_view();
        update_grant();
        if (moving_or_sizing) return;
        if (!SetTimer(hwnd, item_page_timer, ui_frame_ms, nullptr)) apply_item_page();
    }

    void defer_item_filter(item_timing::Time input) {
        filter_input = input;
        if (!filter_pending) {
            cancel_item_scroll();
            filter_pending = true;
            cancel_item_page();
            clear_item_selection();
            publish_accessible_view();
            update_item_pager();
            update_grant();
        }
        if (!moving_or_sizing && !SetTimer(hwnd, item_filter_timer, item_filter_delay_ms, nullptr))
            filter_items(ItemFilter::search, input);
        item_timing::mark("search.input_feedback", input);
    }

    void filter_items(ItemFilter trigger = ItemFilter::initial, item_timing::Time input_time = {}) {
        cancel_item_scroll();
        KillTimer(hwnd, item_filter_timer);
        cancel_item_page();
        if (trigger == ItemFilter::search) item_timing::mark("search.debounce", input_time);
        const auto scan_start = item_timing::now();
        const int selected = static_cast<int>(SendMessageW(category, CB_GETCURSEL, 0, 0));
        const std::wstring input = lowercase(input_value(search));
        const auto first = input.find_first_not_of(L" \t");
        const auto query = first == std::wstring::npos ? std::wstring_view{} :
            std::wstring_view(input).substr(first, input.find_last_not_of(L" \t") - first + 1);
        next_filtered.clear();
        for (std::size_t i = 0; i < catalog_rows.size(); ++i) {
            const auto& row = catalog_rows[i];
            if (selected > 0 && row.category_index != selected) continue;
            if (!query.empty() && row.search_key.find(query) == std::wstring::npos) continue;
            next_filtered.push_back(i);
        }
        if (trigger != ItemFilter::initial)
            item_timing::mark(trigger == ItemFilter::search ? "search.scan" : "category.scan", scan_start);
        const auto apply_start = item_timing::now();
        refiltering = true;
        const bool changed = next_filtered != filtered;
        const bool redraw = changed && IsWindowVisible(item_list);
        if (redraw) SendMessageW(item_list, WM_SETREDRAW, FALSE, 0);
        clear_item_selection();
        if (changed) {
            filtered.swap(next_filtered);
            item_page = 0;
            replace_item_rows();
            const RECT count_area = bounds(rail_width + 26, 184, 175, 27);
            InvalidateRect(hwnd, &count_area, FALSE);
        }
        if (redraw) {
            SendMessageW(item_list, WM_SETREDRAW, TRUE, 0);
            InvalidateRect(item_list, nullptr, FALSE);
        }
        refiltering = false;
        filter_pending = false;
        if (!changed && trigger != ItemFilter::initial) publish_accessible_items();
        else publish_accessible_view();
        update_item_pager();
        update_grant();
        if (trigger != ItemFilter::initial) {
            const bool search = trigger == ItemFilter::search;
            item_timing::mark(search ? "search.results.apply" : "category.results.apply", apply_start);
            item_timing::mark(search ? "search.input_to_result" : "category.input_to_result", input_time);
            if (changed) {
                painted_filter = trigger;
                filter_applied = item_timing::now();
            }
        }
    }

    void list_painted() {
        item_timing::mark("catalog.first_open.paint", std::exchange(first_items_open, {}));
        item_timing::mark(painted_filter == ItemFilter::search ? "search.results.paint" : "category.results.paint",
                          std::exchange(filter_applied, {}));
    }

    void update_catalog() {
        const auto& items = item_catalog;
        const auto search_fields_start = item_timing::now();
        catalog_rows.reserve(items.size());
        filtered.reserve(items.size());
        next_filtered.reserve(items.size());
        categories.clear();
        for (const Item& item : items) {
            const auto existing = std::ranges::find(categories, item.category);
            const int category_index = static_cast<int>(existing - categories.begin()) + 1;
            if (existing == categories.end()) categories.push_back(item.category);
            const auto category_zh = category_label(item.category, Language::zh);
            const auto category_en = category_label(item.category, Language::en);
            const auto id = item_hex(item.id);
            std::wstring key;
            key.reserve(item.name_en.size() + item.name_zh.size() + item.category.size() +
                        category_zh.size() + category_en.size() + 15);
            key.append(item.name_en).append(L" ").append(item.name_zh).append(L" ");
            key.append(item.category).append(L" ").append(category_zh).append(L" ").append(category_en)
                .append(L" 0x").append(id.data());
            catalog_rows.push_back({display_name(item, Language::zh), display_name(item, Language::en),
                                    category_zh, category_en, id, lowercase(std::move(key)), category_index});
        }
        item_timing::mark("catalog.search_fields", search_fields_start);
        catalog_ready = true;
        update_category_list(0);
        filter_items();
    }

    void update_category_list(int selection) {
        SendMessageW(category, CB_RESETCONTENT, 0, 0);
        SendMessageW(category, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(tr(L"全部分类", L"All Categories")));
        for (const std::wstring& value : categories) {
            const auto label = category_label(value, language);
            SendMessageW(category, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.data()));
        }
        SendMessageW(category, CB_SETCURSEL, selection >= 0 ? selection : 0, 0);
    }

    void update_search_prompt() {
        SendMessageW(search, EM_SETCUEBANNER, FALSE,
                     reinterpret_cast<LPARAM>(tr(L"搜索物品名称或 ID", L"Search item name or ID")));
    }

    void update_attribute_prompts() {
        for (HWND input : attribute_inputs)
            SendMessageW(input, EM_SETCUEBANNER, FALSE, reinterpret_cast<LPARAM>(tr(L"数值", L"Value")));
    }

    bool has_attribute_draft() const {
        return std::ranges::any_of(attribute_dirty, [](bool dirty) { return dirty; });
    }

    void update_attribute_button() {
        set_enabled(apply_attributes_button, !attribute_submission_pending && has_attribute_draft());
    }

    void update_attribute_draft(std::size_t index) {
        if (updating_attribute_inputs) return;
        const auto baseline = attributes ? std::to_wstring(attributes->values[index]) : std::wstring{};
        attribute_dirty[index] = input_value(attribute_inputs[index]) != baseline;
        if (!has_attribute_draft()) attribute_draft_generation.reset();
        else if (attributes) attribute_draft_generation = attributes->character_generation;
        update_attribute_button();
    }

    void show_attributes(std::optional<AttributeSnapshot> snapshot, bool applied = false) {
        const bool replaced = snapshot && attribute_draft_generation &&
                              snapshot->character_generation != *attribute_draft_generation;
        if (!applied && !replaced && snapshot == attributes) return;
        if (applied || replaced) {
            attribute_dirty.fill(false);
            attribute_draft_generation.reset();
        }
        attributes = snapshot;
        if (attributes && has_attribute_draft()) attribute_draft_generation = attributes->character_generation;
        updating_attribute_inputs = true;
        for (std::size_t i = 0; i < attribute_inputs.size(); ++i) {
            if (attribute_dirty[i]) continue;
            if (attributes) set_input_value(attribute_inputs[i], attributes->values[i], true);
            else if (GetWindowTextLengthW(attribute_inputs[i])) SetWindowTextW(attribute_inputs[i], L"");
        }
        updating_attribute_inputs = false;
        update_attribute_button();
        if (page != Page::stats) return;
        const RECT level_area = bounds(rail_width + 26, 477, 240, 35);
        InvalidateRect(hwnd, &level_area, FALSE);
        if (replaced && !applied)
            report({false, {L"角色已重新载入或切换，已刷新属性数值。",
                            L"The character reloaded or changed. Attribute values were refreshed."}});
    }

    void set_attribute_submission_pending(bool pending) {
        attribute_submission_pending = pending;
        for (HWND input : attribute_inputs) SendMessageW(input, EM_SETREADONLY, pending, 0);
        update_attribute_button();
    }

    void update_feature_button(std::size_t i) {
        std::wstring label = features[i].label.get(language);
        switch (toggle_states[i]) {
        case ToggleState::preset: label += tr(L"，待启用", L", mods not enabled"); break;
        case ToggleState::waiting: label += tr(L"，等待载入", L", waiting to apply"); break;
        case ToggleState::applied: label += tr(L"，已生效", L", applied"); break;
        default: break;
        }
        SetWindowTextW(buttons[i], label.c_str());
        InvalidateRect(buttons[i], nullptr, FALSE);
    }

    void switch_language() {
        language = language == Language::zh ? Language::en : Language::zh;
        SetWindowTextW(hwnd, title());
        SetWindowTextW(warning_label, online_warning.get(language));
        for (std::size_t i = 0; i < nav.size(); ++i) SetWindowTextW(nav[i], pages[i].nav.get(language));
        for (std::size_t i = 0; i < buttons.size(); ++i) update_feature_button(i);
        for (const int id : {unlock_id, language_id, grant_id, item_previous_page_id, item_next_page_id,
                             hotkey_toggle_id, apply_attributes_id, github_id, collection_filter_id})
            SetDlgItemTextW(hwnd, id, button_text(id));
        update_collection_view(true);
        update_hotkey_labels();
        update_search_prompt();
        update_attribute_prompts();
        update_category_list(static_cast<int>(SendMessageW(category, CB_GETCURSEL, 0, 0)));
        const auto names = item_column_names();
        for (int i = 0; i < static_cast<int>(names.size()); ++i) {
            LVCOLUMNW column{};
            column.mask = LVCF_TEXT;
            column.pszText = const_cast<wchar_t*>(names[i]);
            ListView_SetColumn(item_list, i, &column);
        }
        if (native_item_count && IsWindowVisible(item_list))
            NotifyWinEvent(EVENT_OBJECT_REORDER, item_list, OBJID_CLIENT, CHILDID_SELF);
        publish_accessible_items();
        refresh_grant_receipt();
        RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
        if (!save_ui_language(language))
            report({false, {L"语言已切换，但无法保存语言设置。", L"Language changed, but the setting could not be saved."}});
    }

    void sync_app_view(bool grant_available, item_timing::Time finished = {}) {
        can_grant = grant_available;
        if (const auto receipt = app.take_grant_receipt()) {
            item_timing::mark("grant.delayed.delivery", finished);
            show_grant_receipt(*receipt, true);
        }
        const Status& status = app.status();
        const bool connection_changed = status.writable != previous_status.writable ||
                                        status.armed != previous_status.armed || status.found != previous_status.found;
        const bool status_changed = connection_changed || status.pid != previous_status.pid || status.message != previous_status.message;
        if (status_changed) {
            notice.clear();
            if (status.armed != previous_status.armed) SetWindowTextW(unlock, mode_button_text(status, language));
            previous_status = status;
            if (connection_changed) InvalidateRect(unlock, nullptr, FALSE);
            update_status_timer();
            update_hotkey_timer();
            invalidate_status();
        }
        for (std::size_t i = 0; i < buttons.size(); ++i) {
            const Feature& feature = features[i];
            const bool requested = feature.toggle && app.requested(feature.action);
            const bool applied = feature.toggle && app.enabled(feature.action);
            const bool available = app.available(feature.action) || (!feature.toggle && !status.writable);
            const auto state = applied ? ToggleState::applied
                : requested ? (status.armed ? ToggleState::waiting : ToggleState::preset) : ToggleState::off;
            if (available != availability[i]) {
                availability[i] = available;
                EnableWindow(buttons[i], available);
            }
            if (state != toggle_states[i]) {
                toggle_states[i] = state;
                update_feature_button(i);
            }
        }
        set_enabled(speed, !app.requested(Action::speed));
        update_grant();
    }

    void report(Result result, HWND input = nullptr, bool integral = true) {
        if (input && result.amount) set_input_value(input, *result.amount, integral);
        notice = std::move(result.message);
        notice_ok = result.ok;
        invalidate_status();
    }

    void show_grant_receipt(const Result& result, bool final = false) {
        receipt_ok = result.ok;
        item_receipt_message = result.message;
        if (final) receipt_published = item_timing::now();
        refresh_grant_receipt();
    }

    void refresh_grant_receipt() {
        if (item_receipt_message.empty()) return;
        std::wstring label = item_receipt_message.get(language);
        if (receipt_item) label.append(L"  ·  ").append(display_name(*receipt_item, language));
        SetWindowTextW(item_receipt, label.c_str());
        if (page == Page::items) ShowWindow(item_receipt, SW_SHOWNA);
        InvalidateRect(item_receipt, nullptr, TRUE);
    }

    void receipt_painted() {
        item_timing::mark("grant.click.feedback", std::exchange(grant_feedback, {}));
        if (receipt_published != item_timing::Time{}) {
            item_timing::mark("grant.receipt.paint", std::exchange(receipt_published, {}));
            item_timing::mark("grant.total", std::exchange(grant_clicked, {}));
        }
    }

    void update_status_timer() {
        const UINT interval = previous_status.found && previous_status.armed ? active_status_poll_ms : idle_status_poll_ms;
        if (interval != status_interval && SetTimer(hwnd, status_timer, interval, nullptr)) status_interval = interval;
    }

    // A single operation owns App until completion. The window uses the last completed view.
    bool start_app_task(AppWork kind = AppWork::poll, AppOperation operation = {}, FeatureFeedback feedback = {}) {
        if (app_work.valid()) return false;
        const bool sample_attributes = kind != AppWork::close &&
                                       (page == Page::stats || kind == AppWork::attributes || feedback.reset_attributes);
        const auto now = GetTickCount64();
        const auto visit = kind == AppWork::poll && page == Page::collections && now >= next_collection_sample
            ? std::make_optional(collection_visit) : std::nullopt;
        auto run = [application = &app, kind, operation = std::move(operation), sample_attributes, visit] {
            AppUpdate update;
            if (operation) update.result = operation(*application);
            else application->poll();
            if (kind == AppWork::grant) update.grant_pending = application->grant_pending();
            update.attributes_sampled = sample_attributes;
            if (sample_attributes) update.attributes = application->read_attributes();
            update.collection_visit = visit;
            if (visit) update.collections = application->read_collections();
            update.can_grant = application->can_grant();
            update.finished = item_timing::now();
            return update;
        };
        auto task = std::make_unique<AppTask>(hwnd, std::packaged_task<AppUpdate()>(std::move(run)));
        auto result = task->run.get_future();
        auto* context = task.release();
        if (!TrySubmitThreadpoolCallback(run_app_task, context, nullptr)) {
            delete context;
            return false;
        }
        app_work = std::move(result);
        app_work_kind = kind;
        feature_feedback = feedback;
        if (visit) next_collection_sample = now + collection_sample_ms;
        return true;
    }

    void when_app_idle(std::function<void()> command) {
        if (close_after_work) return;
        if (app_work.valid()) app_commands.push_back(std::move(command));
        else command();
    }

    void close() {
        const bool already_closing = std::exchange(close_after_work, true);
        app_commands.clear();
        if (!app_work.valid() || app_work_kind != AppWork::grant) grant_request.reset();
        if (!app_work.valid() || app_work_kind != AppWork::attributes) set_attribute_submission_pending(false);
        if (app_work.valid()) {
            if (!already_closing) {
                update_grant();
                report({false, {L"等待当前操作完成后关闭。", L"Waiting for the current operation before closing."}});
            }
            return;
        }
        if (start_app_task(AppWork::close, [](App& application) { return application.prepare_close(); })) return;
        close_after_work = false;
        update_grant();
        report({false, {L"暂时无法关闭，请重试。", L"Unable to close the window. Try again."}});
    }

    void complete_app_task() {
        if (!app_work.valid() || app_work.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) return;
        const auto kind = app_work_kind;
        const auto feedback = feature_feedback;
        AppUpdate update;
        try {
            update = app_work.get();
        } catch (...) {
            update.can_grant = app.can_grant();
            if (kind == AppWork::grant)
                update.result = Result{false, {L"添加结果未能确认，请先核对游戏库存。",
                                               L"Addition could not be verified. Check the in-game inventory."}};
            else if (kind == AppWork::attributes)
                update.result = Result{false, {L"未能确认属性修改结果，请核对当前数值。",
                                               L"The attribute change could not be verified. Check the current values."}};
            else if (kind != AppWork::poll)
                update.result = Result{false, {L"操作未能完成，请重试。", L"The operation failed. Try again."}};
        }
        if (kind == AppWork::close) {
            close_after_work = false;
            if (update.result && update.result->ok) {
                DestroyWindow(hwnd);
                return;
            }
            sync_app_view(update.can_grant, update.finished);
            if (update.result) report(std::move(*update.result));
            return;
        }
        if (kind == AppWork::grant) {
            const auto request = std::exchange(grant_request, std::nullopt);
            if (request && update.result) {
                item_timing::mark("grant.completed.delivery", update.finished);
                const auto& result = *update.result;
                if (result.ok && result.amount && !filter_pending && selected_item() == request->item &&
                    input_value(quantity) == std::to_wstring(request->quantity))
                    set_input_value(quantity, *result.amount, true);
                show_grant_receipt(result, !update.grant_pending);
            }
        }
        if (kind == AppWork::attributes) set_attribute_submission_pending(false);
        if (close_after_work) {
            grant_request.reset();
            close();
            return;
        }
        sync_app_view(update.can_grant, update.finished);
        if (update.attributes_sampled) {
            const bool refresh = kind == AppWork::attributes || feedback.reset_attributes;
            show_attributes(update.attributes, refresh && update.result && update.result->ok);
        }
        if (page == Page::collections && update.collection_visit == collection_visit &&
            update.collections != collection_progress) {
            collection_progress = std::move(update.collections);
            update_collection_view();
        }
        if (update.result && kind != AppWork::grant)
            report(std::move(*update.result), feedback.input, feedback.integral);
        while (!app_work.valid() && !app_commands.empty()) {
            auto command = std::move(app_commands.front());
            app_commands.pop_front();
            command();
        }
    }

    void status_tick() {
        complete_app_task(); // Also delivers completion if posting a message failed.
        if (!app_work.valid() && !close_after_work && IsWindow(hwnd)) start_app_task();
    }

    void start_feature(AppOperation operation, FeatureFeedback feedback = {}) {
        if (!start_app_task(AppWork::feature, std::move(operation), feedback))
            report({false, {L"暂时无法执行操作，请重试。", L"Unable to start the operation. Try again."}});
    }

    bool confirm(const wchar_t* title, const wchar_t* message) {
        if (confirming) return false;
        const TASKDIALOG_BUTTON buttons[] = {{IDYES, tr(L"是", L"Yes")}, {IDNO, tr(L"否", L"No")}};
        TASKDIALOGCONFIG dialog{};
        dialog.cbSize = sizeof(dialog);
        dialog.hwndParent = hwnd;
        dialog.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
        dialog.pszWindowTitle = title;
        dialog.pszMainIcon = TD_WARNING_ICON;
        dialog.pszContent = message;
        dialog.cButtons = static_cast<UINT>(std::size(buttons));
        dialog.pButtons = buttons;
        dialog.nDefaultButton = IDNO;
        int choice = IDNO;
        confirming = true;
        const HRESULT result = TaskDialogIndirect(&dialog, &choice, nullptr, nullptr);
        confirming = false;
        if (FAILED(result))
            report({false, {L"无法打开确认对话框。", L"Unable to open the confirmation dialog."}});
        return SUCCEEDED(result) && choice == IDYES;
    }

    void activate(std::size_t index, bool from_hotkey = false) {
        if (!availability[index]) return;
        const Feature& feature = features[index];
        const Action action = feature.action;
        if (!feature.toggle && !previous_status.writable) {
            report({false, {L"请先启用离线修改并载入角色，再提交此操作。",
                            L"Enable Offline Mods and load a character before submitting this action."}});
            return;
        }
        double value = 0;
        if (action == Action::souls_add && !normalize_input(souls, 1, 999999999, true, value)) {
            report({false, {L"请输入整数魂数量。", L"Enter a whole number of souls."}});
            return;
        }
        if (action == Action::speed && toggle_states[index] == ToggleState::off && !normalize_input(speed, 0.1, 10, false, value)) {
            report({false, {L"请输入有效的速度倍率。", L"Enter a valid speed multiplier."}});
            return;
        }
        if (action == Action::reset_level &&
            !confirm(tr(L"重置等级", L"Reset Level"),
                     tr(L"确定将当前角色的九项属性和等级恢复到起始职业的数值？",
                        L"Reset all nine attributes and the level to this character's starting class values?")))
            return;
        const HWND input = action == Action::souls_add ? souls : action == Action::speed ? speed : nullptr;
        const auto invoked_binding = hotkeys[index];
        when_app_idle([this, action, value, input, from_hotkey, invoked_binding, index] {
            if (from_hotkey && (!hotkeys_enabled || !hotkey_context_eligible() || hotkeys[index] != invoked_binding))
                return;
            start_feature([action, value](App& application) { return application.invoke(action, value); },
                          {input, action != Action::speed, action == Action::reset_level});
        });
    }

    void submit_attributes() {
        if (page != Page::stats || attribute_submission_pending || close_after_work || !has_attribute_draft()) return;
        if (!previous_status.writable || !attributes) {
            report({false, {L"请先启用离线修改并载入角色，再应用属性。",
                            L"Enable Offline Mods and load a character before applying attributes."}});
            return;
        }
        AttributeChanges changes{*attributes, {}};
        for (std::size_t i = 0; i < attribute_inputs.size(); ++i) {
            if (!attribute_dirty[i]) continue;
            const auto value = read_number(attribute_inputs[i], true);
            if (!value) {
                SetFocus(attribute_inputs[i]);
                SendMessageW(attribute_inputs[i], EM_SETSEL, 0, -1);
                report({false, {L"请输入整数属性值。", L"Enter a whole number for the attribute."}});
                return;
            }
            changes.targets[i] = static_cast<int>(std::clamp(*value, 1.0, static_cast<double>(attribute_max)));
        }
        set_attribute_submission_pending(true);
        report({true, {L"正在应用属性并核对数值…", L"Applying and verifying attributes…"}});
        when_app_idle([this, changes] {
            if (start_app_task(AppWork::attributes, [changes](App& application) { return application.edit_attributes(changes); }))
                return;
            set_attribute_submission_pending(false);
            report({false, {L"无法开始修改属性，请重试。", L"Unable to start editing attributes. Try again."}});
        });
    }

    void grant_selected() {
        const auto clicked = item_timing::now();
        if (page != Page::items || filter_pending || refiltering || queued_item_page || grant_request || close_after_work) return;
        update_selection();
        const Item* item = selected_item();
        if (!item) return;
        if (!previous_status.writable) {
            receipt_item = item;
            show_grant_receipt({false, {L"请先启用离线修改并载入角色，再添加选中的物品。",
                                        L"Enable Offline Mods and load a character before adding this item."}});
            return;
        }
        if (!can_grant) return;
        double count = 1;
        if (item_accepts_quantity(item->id) && !normalize_input(quantity, 1, 999, true, count)) {
            receipt_item = item;
            show_grant_receipt({false, {L"请输入整数物品数量。", L"Enter a whole number of items."}});
            return;
        }
        receipt_item = item;
        grant_clicked = grant_feedback = clicked;
        grant_request = GrantRequest{item, static_cast<int>(count), clicked};
        update_grant();
        show_grant_receipt({false, {L"正在提交，等待库存核对…", L"Adding item, awaiting inventory verification…"}});
        when_app_idle([this] {
            const auto request = *grant_request;
            if (can_grant && start_app_task(AppWork::grant, [request](App& application) {
                    item_timing::mark("grant.queue", request.clicked);
                    return application.grant(*request.item, request.quantity);
                }))
                return;
            grant_request.reset();
            update_grant();
            const auto message = can_grant
                ? LocalizedText{L"无法启动添加操作，请重试。", L"Unable to start adding the item. Try again."}
                : LocalizedText{L"当前会话暂不可添加物品。", L"Items cannot be added in this session yet."};
            show_grant_receipt({false, message}, true);
        });
    }

    void update_hotkey_button(std::size_t index) {
        hotkey_labels[index] = hotkey_name(hotkeys[index], language);
        std::wstring caption = binding_label(index, language);
        caption += index == pause_hotkey_index ? tr(L"，", L", ") : tr(L"快捷键，", L" hotkey, ");
        caption += capturing_hotkey == index ? hotkey_capture_text.get(language) : hotkey_labels[index].c_str();
        const HWND control = hotkey_buttons[index];
        if (input_value(control) != caption) SetWindowTextW(control, caption.c_str());
        InvalidateRect(control, nullptr, FALSE);
    }

    void update_hotkey_labels() {
        for (std::size_t i = 0; i < hotkeys.size(); ++i) update_hotkey_button(i);
    }

    void end_hotkey_capture() {
        const auto index = std::exchange(capturing_hotkey, std::nullopt);
        if (!index) return;
        update_hotkey_button(*index);
        read_hotkeys(false);
    }

    void begin_hotkey_capture(std::size_t index) {
        if (confirming || !IsWindowVisible(hotkey_buttons[index]) || capturing_hotkey == index) return;
        end_hotkey_capture();
        SetFocus(hotkey_buttons[index]);
        capturing_hotkey = index;
        update_hotkey_button(index);
        read_hotkeys(false);
        report({true, {L"按下新快捷键。Esc 取消，Delete 清除。", L"Press a shortcut. Esc cancels, Delete clears."}});
    }

    void change_hotkey(std::size_t index, Hotkey binding) {
        const auto prior = std::ranges::find(hotkeys, binding);
        if (binding.key && prior != hotkeys.end() && prior != hotkeys.begin() + index) {
            const auto other = static_cast<std::size_t>(prior - hotkeys.begin());
            report({false, {L"此按键已绑定到「" + std::wstring(binding_label(other, Language::zh)) + L"」。",
                            L"This shortcut is already bound to " + std::wstring(binding_label(other, Language::en)) + L"."}});
            return;
        }
        auto draft = hotkeys;
        draft[index] = binding;
        if (draft != hotkeys && !save_hotkeys(draft)) {
            report({false, {L"无法保存快捷键，请重试。", L"Unable to save the shortcut. Try again."}});
            return;
        }
        hotkeys = draft;
        if (capturing_hotkey == index) end_hotkey_capture();
        else {
            update_hotkey_button(index);
            read_hotkeys(false);
        }
        const auto message = binding.key
            ? LocalizedText{L"已绑定 " + hotkey_name(binding, Language::zh) + L"。",
                            L"Assigned " + hotkey_name(binding, Language::en) + L"."}
            : LocalizedText{L"已清除此快捷键。", L"Shortcut cleared."};
        report({true, message});
    }

    void capture_hotkey(std::size_t index, UINT key, LPARAM flags) {
        if ((flags & (1LL << 30)) || key == VK_SHIFT || key == VK_CONTROL || key == VK_MENU) return;
        if (key == VK_ESCAPE) {
            end_hotkey_capture();
            report({true, {L"已取消改绑。", L"Shortcut change canceled."}});
            return;
        }
        const UINT mods = (GetKeyState(VK_CONTROL) < 0 ? MOD_CONTROL : 0) |
                          (GetKeyState(VK_MENU) < 0 ? MOD_ALT : 0) |
                          (GetKeyState(VK_SHIFT) < 0 ? MOD_SHIFT : 0);
        if (key == VK_DELETE && !mods) {
            change_hotkey(index, {});
            return;
        }
        const Hotkey binding{key, mods};
        if (GetKeyState(VK_LWIN) < 0 || GetKeyState(VK_RWIN) < 0 || !valid_hotkey(binding)) {
            report({false, {L"此按键不可用于绑定。请选择字母、数字、功能键或小键盘键。",
                            L"This key cannot be bound. Try a letter, number, function key or numpad key."}});
            return;
        }
        change_hotkey(index, binding);
    }

    void hotkey_menu(std::size_t index, LPARAM location) {
        if (confirming) return;
        const HMENU menu = CreatePopupMenu();
        if (!menu) return;
        AppendMenuW(menu, MF_STRING, 1, tr(L"清除此快捷键", L"Clear Shortcut"));
        AppendMenuW(menu, MF_STRING, 2, tr(L"恢复此项默认", L"Restore Default"));
        if (index == pause_hotkey_index)
            AppendMenuW(menu, MF_STRING, 3, tr(L"恢复全部默认", L"Restore All Defaults"));
        POINT point{static_cast<short>(LOWORD(location)), static_cast<short>(HIWORD(location))};
        if (point.x == -1 && point.y == -1) {
            RECT rect{};
            GetWindowRect(hotkey_buttons[index], &rect);
            point = {rect.left, rect.bottom};
        }
        confirming = true;
        end_hotkey_capture();
        const UINT command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
                                            point.x, point.y, 0, hwnd, nullptr);
        DestroyMenu(menu);
        confirming = false;
        if (command == 1) change_hotkey(index, {});
        if (command == 2) change_hotkey(index, default_hotkeys()[index]);
        if (command == 3) {
            const auto defaults = default_hotkeys();
            if (save_hotkeys(defaults)) {
                hotkeys = defaults;
                update_hotkey_labels();
                report({true, {L"已恢复全部默认快捷键。", L"All default shortcuts restored."}});
            } else {
                report({false, {L"无法保存快捷键，请重试。", L"Unable to save the shortcuts. Try again."}});
            }
        }
        read_hotkeys(false);
    }

    void toggle_hotkey_state() {
        hotkeys_enabled = !hotkeys_enabled;
        SetWindowTextW(hotkey_toggle, button_text(hotkey_toggle_id));
        InvalidateRect(hotkey_toggle, nullptr, FALSE);
    }

    bool hotkey_context_eligible() const {
        if (capturing_hotkey || confirming || moving_or_sizing) return false;
        const HWND front = GetForegroundWindow();
        if (front == hwnd) {
            const HWND focus = GetFocus();
            return focus && !category_open && focus != category && !edit_control(focus);
        }
        if (!front || !previous_status.writable) return false;
        DWORD pid = 0;
        GetWindowThreadProcessId(front, &pid);
        return pid && pid == previous_status.pid;
    }

    void update_hotkey_timer() {
        const UINT interval = previous_status.writable || GetForegroundWindow() == hwnd ? hotkey_poll_ms : idle_hotkey_poll_ms;
        if (interval != hotkey_interval && SetTimer(hwnd, hotkey_timer, interval, nullptr)) hotkey_interval = interval;
    }

    void read_hotkeys(bool allow_actions = true) {
        if (!hotkey_context_eligible()) {
            hotkey_context_ready = false;
            return;
        }
        const bool was_eligible = std::exchange(hotkey_context_ready, true);
        bool can_trigger = allow_actions && was_eligible;
        std::array<std::optional<bool>, 256> readings{};
        std::optional<UINT> modifiers;
        const auto pressed = [&](std::size_t index) -> bool {
            const auto binding = hotkeys[index];
            if (!binding.key || binding.key >= readings.size()) {
                keys[index] = false;
                return false;
            }
            auto& cached = readings[binding.key];
            if (!cached) cached = key_down(static_cast<int>(binding.key));
            const bool down = *cached;
            const bool was_down = std::exchange(keys[index], down);
            if (!can_trigger || !down || was_down) return false;
            if (!modifiers) {
                modifiers = (key_down(VK_CONTROL) ? MOD_CONTROL : 0) |
                            (key_down(VK_MENU) ? MOD_ALT : 0) |
                            (key_down(VK_SHIFT) ? MOD_SHIFT : 0) |
                            (key_down(VK_LWIN) || key_down(VK_RWIN) ? MOD_WIN : 0);
            }
            return binding.modifiers == *modifiers;
        };
        if (pressed(pause_hotkey_index)) {
            toggle_hotkey_state();
            can_trigger = false; // Refresh held keys before resuming feature shortcuts.
        }
        if (!hotkeys_enabled) return;
        for (std::size_t i = 0; i < std::size(features); ++i)
            if (pressed(i)) activate(i, true);
    }

    LRESULT notify(NMHDR& header) {
        if (header.hwndFrom == collection_list) {
            if (header.code == LVN_ODFINDITEMW) return -1;
            if (header.code == LVN_GETDISPINFOW) {
                auto& info = reinterpret_cast<NMLVDISPINFOW&>(header).item;
                if ((info.mask & LVIF_TEXT) && info.pszText && info.cchTextMax > 0 && info.iItem >= 0 &&
                    static_cast<std::size_t>(info.iItem) < collection_rows.size()) {
                    const auto row = collection_rows[static_cast<std::size_t>(info.iItem)];
                    const auto* obtained = collection_result(selected_collection);
                    const wchar_t* label = collections[selected_collection].entries[row].name.get(language);
                    if (info.iSubItem == 1) {
                        label = !obtained ? tr(L"待检测", L"Unknown")
                                : obtained->test(row) ? tr(L"已收集", L"Collected")
                                : tr(L"缺少", L"Missing");
                    }
                    lstrcpynW(info.pszText, label, info.cchTextMax);
                }
            }
            return 0;
        }
        if (header.hwndFrom != item_list) return 0;
        if (header.code == LVN_ODFINDITEMW) return -1;
        if (header.code == LVN_ENDSCROLL || header.code == LVN_ITEMCHANGED || header.code == LVN_ODSTATECHANGED)
            publish_accessible_view();
        if (header.code == LVN_GETDISPINFOW) {
            auto& info = reinterpret_cast<NMLVDISPINFOW&>(header).item;
            if ((info.mask & LVIF_TEXT) && info.pszText && info.cchTextMax > 0) {
                const auto index = catalog_index(info.iItem);
                const wchar_t* value = L"";
                if (index && *index < catalog_rows.size()) {
                    const auto& row = catalog_rows[*index];
                    if (info.iSubItem == 0) value = (language == Language::en ? row.name_en : row.name_zh).data();
                    if (info.iSubItem == 1) value = (language == Language::en ? row.category_en : row.category_zh).data();
                    if (info.iSubItem == 2) value = row.id.data();
                }
                lstrcpynW(info.pszText, value, info.cchTextMax);
            }
        }
        if (!filter_pending && !refiltering && !queued_item_page && !selection_update_queued &&
            (header.code == LVN_ITEMCHANGED || header.code == LVN_ODSTATECHANGED)) {
            const UINT old_state = header.code == LVN_ITEMCHANGED ? reinterpret_cast<NMLISTVIEW&>(header).uOldState
                                                                : reinterpret_cast<NMLVODSTATECHANGE&>(header).uOldState;
            const UINT new_state = header.code == LVN_ITEMCHANGED ? reinterpret_cast<NMLISTVIEW&>(header).uNewState
                                                                : reinterpret_cast<NMLVODSTATECHANGE&>(header).uNewState;
            if ((old_state ^ new_state) & LVIS_SELECTED) {
                selection_update_queued = PostMessageW(hwnd, item_selection_message, 0, 0) != FALSE;
            }
        }
        return 0;
    }

    void command(int id, int code, HWND source) {
        if ((code == EN_SETFOCUS || code == EN_KILLFOCUS) && edit_control(source)) {
            read_hotkeys(false);
            return;
        }
        if (code == EN_CHANGE && id >= attribute_value_id && id < attribute_value_id + static_cast<int>(attribute_count)) {
            update_attribute_draft(static_cast<std::size_t>(id - attribute_value_id));
            return;
        }
        if (id == category_id && (code == CBN_DROPDOWN || code == CBN_CLOSEUP)) {
            category_open = code == CBN_DROPDOWN;
            if (category_open) cancel_item_scroll();
            publish_accessible_view();
            read_hotkeys(false);
            return;
        }
        if ((id == search_id && code == EN_CHANGE) || (id == category_id && code == CBN_SELCHANGE)) {
            if (catalog_ready) {
                const auto input = item_timing::now();
                if (id == search_id) {
                    defer_item_filter(input);
                } else {
                    filter_items(ItemFilter::category, input);
                    item_timing::mark("category.input_feedback", input);
                }
            }
            return;
        }
        if (code != BN_CLICKED) return;
        if (id >= nav_id && id < nav_id + static_cast<int>(nav.size())) {
            const Page old_page = page;
            page = static_cast<Page>(id - nav_id);
            if (old_page == page) return;
            end_hotkey_capture();
            if (old_page == Page::items) {
                cancel_item_page();
                update_item_page_buttons();
            }
            if (old_page == Page::stats) show_attributes(std::nullopt);
            if (page == Page::collections) {
                ++collection_visit;
                next_collection_sample = 0;
                collection_progress.reset();
                update_collection_view(true);
            }
            const bool first_open = page == Page::items && !items_opened;
            const auto open_start = first_open ? item_timing::now() : item_timing::Time{};
            if (first_open) {
                items_opened = true;
                first_items_open = open_start;
            }
            InvalidateRect(nav[static_cast<unsigned>(old_page)], nullptr, FALSE);
            InvalidateRect(nav[static_cast<unsigned>(page)], nullptr, FALSE);
            layout();
            update_grant();
            if ((page == Page::stats || page == Page::collections) && !app_work.valid() && !close_after_work)
                start_app_task();
            if (first_open) item_timing::mark("catalog.first_open.apply", open_start);
        } else if (id >= collection_group_id && id < collection_group_id + static_cast<int>(collection_groups.size())) {
            const auto group = static_cast<std::size_t>(id - collection_group_id);
            if (page == Page::collections && selected_collection != group) {
                selected_collection = group;
                update_collection_view(true);
            }
        } else if (id == collection_filter_id && page == Page::collections) {
            collection_missing_only = !collection_missing_only;
            SetWindowTextW(collection_filter, button_text(collection_filter_id));
            update_collection_view(true);
        } else if (id >= action_id && id < action_id + static_cast<int>(buttons.size())) {
            activate(static_cast<std::size_t>(id - action_id));
        } else if (id == grant_id) {
            grant_selected();
        } else if (id == apply_attributes_id) {
            submit_attributes();
        } else if (id == item_previous_page_id || id == item_next_page_id) {
            navigate_item_page(id == item_next_page_id);
        } else if (id >= hotkey_bind_id && id < hotkey_toggle_id) {
            begin_hotkey_capture(static_cast<std::size_t>(id - hotkey_bind_id));
        } else if (id == hotkey_toggle_id) {
            toggle_hotkey_state();
            read_hotkeys(false);
        } else if (id == language_id) {
            switch_language();
        } else if (id == github_id) {
            if (reinterpret_cast<INT_PTR>(ShellExecuteW(hwnd, L"open", github_repository, nullptr, nullptr,
                                                        SW_SHOWNORMAL)) <= 32)
                report({false, {L"无法打开 GitHub 项目页面。", L"Could not open the GitHub project page."}});
        } else if (id == unlock_id) {
            when_app_idle([this] {
                start_feature([](App& application) { return application.unlock(); });
            });
        }
    }
};

LRESULT CALLBACK window_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    auto* window = reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto& create = *reinterpret_cast<const CREATESTRUCTW*>(lparam);
        window = static_cast<Window*>(create.lpCreateParams);
        window->hwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(window));
    }
    if (!window) return DefWindowProcW(hwnd, message, wparam, lparam);

    switch (message) {
    case WM_CREATE:
        window->create();
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(wparam) == WA_INACTIVE) window->end_hotkey_capture();
        window->update_hotkey_timer();
        window->read_hotkeys(false);
        break;
    case WM_ACTIVATEAPP:
        window->update_hotkey_timer();
        window->read_hotkeys(false);
        break;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd, &ps);
        window->paint(dc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_SIZE:
        if (wparam == SIZE_MINIMIZED) window->cancel_item_scroll();
        else window->request_layout();
        return 0;
    case WM_ENTERSIZEMOVE:
        window->begin_move_or_size();
        return 0;
    case WM_EXITSIZEMOVE:
        window->end_move_or_size();
        return 0;
    case WM_GETMINMAXINFO: {
        auto* info = reinterpret_cast<MINMAXINFO*>(lparam);
        info->ptMinTrackSize = {window->sx(850), window->sx(617)};
        return 0;
    }
    case WM_DPICHANGED: {
        window->cancel_item_scroll();
        window->dpi = LOWORD(wparam);
        window->apply_fonts();
        const RECT& proposed = *reinterpret_cast<const RECT*>(lparam);
        SetWindowPos(hwnd, nullptr, proposed.left, proposed.top, proposed.right - proposed.left,
                     proposed.bottom - proposed.top, SWP_NOZORDER | SWP_NOACTIVATE);
        window->request_layout();
        return 0;
    }
    case WM_SETTINGCHANGE:
        window->update_item_wheel_settings();
        break;
    case WM_MOUSEWHEEL: {
        const POINTS screen = MAKEPOINTS(lparam);
        POINT cursor{screen.x, screen.y};
        RECT list_area{};
        if (IsWindowVisible(window->item_list) && GetClientRect(window->item_list, &list_area) &&
            ScreenToClient(window->item_list, &cursor) && PtInRect(&list_area, cursor) && window->scroll_items(wparam))
            return 0;
        break;
    }
    case WM_TIMER:
        if (wparam == status_timer &&
            (!window->moving_or_sizing || window->previous_status.armed || window->close_after_work ||
             window->grant_request || !window->app_commands.empty()))
            window->status_tick();
        if (wparam == hotkey_timer && !window->moving_or_sizing) window->read_hotkeys();
        if (wparam == item_filter_timer && window->filter_pending && !window->moving_or_sizing)
            window->filter_items(ItemFilter::search, window->filter_input);
        if (wparam == item_page_timer && !window->moving_or_sizing) window->apply_item_page();
        if (wparam == layout_timer) window->apply_pending_layout();
        if (wparam == item_wheel_timer && window->item_wheel_active) window->apply_item_wheel_scroll();
        if (wparam == item_thumb_timer && window->item_thumb_active) window->apply_item_thumb();
        return 0;
    case item_selection_message:
        window->update_selection();
        return 0;
    case item_accessibility_message:
        window->accessible_item_action(wparam, lparam);
        return 0;
    case app_work_message:
        window->complete_app_task();
        return 0;
    case WM_COMMAND:
        window->command(LOWORD(wparam), HIWORD(wparam), reinterpret_cast<HWND>(lparam));
        return 0;
    case WM_NOTIFY:
        return window->notify(*reinterpret_cast<NMHDR*>(lparam));
    case WM_DRAWITEM:
        if (window->draw_button(*reinterpret_cast<const DRAWITEMSTRUCT*>(lparam))) return TRUE;
        break;
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
    case WM_CTLCOLORSTATIC:
        if (reinterpret_cast<HWND>(lparam) == window->warning_label) {
            SetBkColor(reinterpret_cast<HDC>(wparam), accent_surface);
            SetTextColor(reinterpret_cast<HDC>(wparam), accent);
            return reinterpret_cast<LRESULT>(window->warning_background);
        }
        SetBkColor(reinterpret_cast<HDC>(wparam), surface);
        SetTextColor(reinterpret_cast<HDC>(wparam),
                     reinterpret_cast<HWND>(lparam) == window->item_receipt && !window->receipt_ok ? accent : primary);
        return reinterpret_cast<LRESULT>(window->edit_background);
    case WM_CLOSE:
        window->close();
        return 0;
    case WM_DESTROY:
        window->cancel_item_scroll();
        KillTimer(hwnd, status_timer);
        KillTimer(hwnd, hotkey_timer);
        KillTimer(hwnd, item_filter_timer);
        KillTimer(hwnd, item_page_timer);
        KillTimer(hwnd, layout_timer);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

} // namespace

int run_window(HINSTANCE instance, int show, App& app) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    struct ComApartment {
        HRESULT result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        ~ComApartment() { if (SUCCEEDED(result)) CoUninitialize(); }
    } com;
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&controls);

    WNDCLASSEXW cls{};
    cls.cbSize = sizeof(cls);
    cls.hInstance = instance;
    cls.lpfnWndProc = window_proc;
    cls.lpszClassName = window_class;
    cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    cls.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(icon_resource));
    cls.hIconSm = cls.hIcon;
    if (!RegisterClassExW(&cls)) return 1;

    Window window(instance, app);
    constexpr DWORD style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
    const UINT dpi = GetDpiForSystem();
    RECT initial{0, 0, MulDiv(1010, dpi, 96), MulDiv(660, dpi, 96)};
    AdjustWindowRectExForDpi(&initial, style, FALSE, 0, dpi);
    const HWND hwnd = CreateWindowExW(0, window_class, window.title(), style, CW_USEDEFAULT,
                                      CW_USEDEFAULT, initial.right - initial.left, initial.bottom - initial.top,
                                      nullptr, nullptr, instance, &window);
    if (!hwnd) return 1;
    constexpr DWORD dark_frame = 20;
    const BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd, dark_frame, &dark, sizeof(dark));
    ShowWindow(hwnd, show);
    UpdateWindow(hwnd);
    MSG message{};
    int status = 0;
    while ((status = static_cast<int>(GetMessageW(&message, nullptr, 0, 0))) > 0) {
        const bool keyboard = message.message >= WM_KEYFIRST && message.message <= WM_KEYLAST;
        if (!keyboard || !IsDialogMessageW(hwnd, &message)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    return status < 0 ? 1 : static_cast<int>(message.wParam);
}

} // namespace ds3
