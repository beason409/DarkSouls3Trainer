#include "window.hpp"
#include "app.hpp"
#include "catalog_accessibility.hpp"
#include "catalog_search.hpp"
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
#include <numeric>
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
constexpr int inventory_list_id = 136;
constexpr int inventory_filter_id = 137;
constexpr int inventory_quantity_id = 138;
constexpr int inventory_sell_id = 139;
constexpr int inventory_clear_id = 140;
constexpr int inventory_rare_id = 141;
constexpr int inventory_bulk_item_id = 142;
constexpr int collection_add_id = 143;
constexpr int collection_select_all_id = 144;
constexpr int inventory_category_id = 145;
constexpr int speed_decrease_id = 160;
constexpr int speed_increase_id = 161;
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
constexpr int speed_step_timer = 8;
constexpr UINT item_selection_message = WM_APP + 1;
constexpr UINT item_accessibility_message = WM_APP + 2;
constexpr UINT app_work_message = WM_APP + 3;
constexpr UINT item_filter_delay_ms = 16;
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
constexpr int collection_add_width = 176;
constexpr ULONGLONG collection_sample_ms = 1000;
constexpr ULONGLONG inventory_sample_ms = 1000;
constexpr std::array inventory_count_columns{56, 77, 66, 80, 76};
constexpr int inventory_category_label_width = 86;
struct InventoryCategoryButton {
    SaleCategory category;
    Phrase label;
};
constexpr InventoryCategoryButton inventory_categories[] = {
    {SaleCategory::all, {L"全部", L"All"}},
    {SaleCategory::weapons, {L"武器", L"Weapons"}},
    {SaleCategory::armor, {L"防具", L"Armor"}},
    {SaleCategory::rings, {L"戒指", L"Rings"}},
    {SaleCategory::goods, {L"道具", L"Goods"}},
    {SaleCategory::ammunition, {L"箭矢", L"Ammo"}},
    {SaleCategory::spells, {L"法术", L"Spells"}},
    {SaleCategory::shields, {L"盾牌", L"Shields"}},
};

constexpr bool has_rare_variants(SaleCategory category) {
    return category == SaleCategory::weapons || category == SaleCategory::shields;
}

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

enum class Page { combat, resources, stats, items, collections, inventory };
enum class ToggleState { off, preset, waiting, applied };
enum class SpeedStep { idle, timer, queued };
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
    {{L"物品添加", L"Add Items"}, {L"按中英文、拼音、分类或 ID 搜索", L"Search by Chinese or English name, pinyin, category, or ID"},
     {L"", L""}, {L"", L""}},
    {{L"收集成就", L"Collections"}, {L"载入角色后自动读取收集进度", L"Collection progress updates while a character is loaded"},
     {L"", L""}, {L"", L""}},
    {{L"背包管理", L"Inventory"}, {L"武器和盾牌按质变与强化等级区分。每种至少留 1 件，已装备物品受保护。",
                                  L"Keep at least one of each variant or stack. Equipped items are protected."},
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
    Phrase description{};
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
    {Action::position_save, Page::resources, 1, 0, {L"保存位置", L"Save Position"}, {VK_DECIMAL, 0}, false,
        {L"记录当前位置和朝向", L"Save spot and facing"}},
    {Action::position_warp, Page::resources, 1, 1, {L"瞬间转移", L"Teleport"}, {VK_ADD, 0}, false,
        {L"传送到已保存的位置", L"Go to saved spot"}},
    {Action::position_undo, Page::resources, 1, 2, {L"撤销瞬移", L"Undo Teleport"}, {VK_SUBTRACT, 0}, false,
        {L"返回上次传送前的位置", L"Return to prior spot"}},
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
    if (category == L"Gesture") return localized(language, L"肢体动作", L"Gestures");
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
    return status.armed ? localized(language, L"关闭离线修改", L"Disable Mods")
                        : localized(language, L"启用离线修改", L"Enable Offline Mods");
}

struct CatalogRow {
    std::wstring_view name_zh, name_en, category_zh, category_en;
    std::array<wchar_t, 9> id;
    CatalogSearchKey search_key;
    int category_index;
};

struct AppUpdate {
    std::optional<Result> result;
    std::optional<AttributeSnapshot> attributes;
    std::optional<CollectionProgress> collections;
    std::optional<std::uint64_t> collection_visit;
    std::optional<InventoryView> inventory;
    std::optional<std::uint64_t> inventory_visit;
    bool attributes_sampled{};
    bool can_grant{};
    bool can_grant_gesture{};
    bool grant_pending{};
    item_timing::Time finished;
};

enum class AppWork { poll, feature, grant, collection_grant, sale, attributes, close };
using AppOperation = std::function<Result(App&)>;

struct FeatureFeedback {
    HWND input{};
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
    HWND speed_decrease = nullptr;
    HWND speed_increase = nullptr;
    SpeedStep speed_step = SpeedStep::idle;
    HWND apply_attributes_button = nullptr;
    std::array<HWND, collection_count> collection_groups{};
    HWND collection_filter = nullptr;
    HWND collection_list = nullptr;
    HWND collection_add = nullptr;
    HWND collection_select_all = nullptr;
    std::array<std::wstring, collection_count> collection_counts;
    std::wstring collection_add_caption;
    std::optional<CollectionProgress> collection_progress;
    std::vector<std::size_t> collection_rows;
    std::size_t selected_collection{};
    bool collection_missing_only = true;
    bool collection_updating = false;
    bool collection_clear_selection = false;
    std::uint64_t collection_visit{};
    ULONGLONG next_collection_sample{};
    HWND inventory_filter = nullptr;
    HWND inventory_list = nullptr;
    HWND inventory_quantity = nullptr;
    HWND inventory_sell = nullptr;
    std::array<HWND, std::size(inventory_categories)> inventory_category_buttons{};
    HWND inventory_clear = nullptr;
    HWND inventory_rare = nullptr;
    HWND inventory_bulk_item = nullptr;
    std::optional<InventoryView> inventory_view;
    std::vector<std::size_t> inventory_rows;
    std::vector<const Item*> inventory_names;
    std::vector<SaleLine> inventory_batch;
    SaleCategory inventory_scope = SaleCategory::all;
    SaleTotals inventory_batch_totals;
    LocalizedText inventory_receipt;
    std::uint64_t inventory_visit{};
    ULONGLONG next_inventory_sample{};
    bool inventory_receipt_ok = true;
    bool inventory_sellable_only = false;
    bool inventory_no_matches = false;
    bool inventory_include_rare = false;
    bool inventory_review_batch = false;
    bool inventory_updating = false;
    bool inventory_submitting = false;
    bool can_sell = false;
    HWND hot = nullptr;
    Page page = Page::combat;
    Status previous_status = app.status();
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
    bool search_composing = false;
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
    bool collection_grant_queued = false;
    bool grant_readback_pending = false;
    bool grant_from_collection = false;
    std::optional<AttributeSnapshot> attributes;
    std::optional<std::uint64_t> attribute_draft_generation;
    std::array<bool, attribute_count> attribute_dirty{};
    bool updating_attribute_inputs = false;
    bool attribute_submission_pending = false;
    bool can_grant = false;
    bool can_grant_gesture = false;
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
        case speed_decrease_id: return tr(L"动作速度减 0.1 倍", L"Decrease speed by 0.1");
        case speed_increase_id: return tr(L"动作速度加 0.1 倍", L"Increase speed by 0.1");
        case item_previous_page_id: return tr(L"上一页", L"Previous");
        case item_next_page_id: return tr(L"下一页", L"Next");
        case language_id: return tr(L"English", L"中文");
        case github_id: return tr(L"GitHub ★ 求赞", L"★ Star on GitHub");
        case collection_filter_id: return collection_missing_only ? tr(L"显示全部", L"Show All")
                                                                    : tr(L"只看缺项", L"Missing Only");
        case collection_add_id: return collection_add_caption.empty() ? collection_action_label() : collection_add_caption.c_str();
        case collection_select_all_id: return collection_clear_selection ? tr(L"清空选择", L"Clear Selection")
                                                                        : tr(L"全选缺项", L"Select All Missing");
        case inventory_filter_id:
            if (!inventory_batch.empty())
                return inventory_review_batch ? tr(L"显示全部", L"Show All") : tr(L"只看已选", L"Show Selected");
            return inventory_sellable_only ? tr(L"显示全部", L"Show All") : tr(L"只看可售重复", L"Sellable Extras");
        case inventory_sell_id: return inventory_batch.empty() ? tr(L"远程出售", L"Sell Remotely")
                                                                : tr(L"出售所选", L"Sell Selected");
        case inventory_clear_id: return tr(L"清空选择", L"Clear Selection");
        case inventory_rare_id: return inventory_include_rare ? tr(L"包括稀有武器和盾牌（开启）", L"Include Rare Weapons & Shields (On)")
                                                               : tr(L"包括稀有武器和盾牌（关闭）", L"Include Rare Weapons & Shields (Off)");
        case inventory_bulk_item_id: {
            const auto* item = selected_inventory();
            return item && inventory_batch_line(item->id) ? tr(L"移出本项", L"Remove Item")
                                                           : tr(L"加入本项", L"Include Item");
        }
        case apply_attributes_id: return tr(L"应用属性", L"Apply Attributes");
        case hotkey_toggle_id: return hotkeys_enabled ? tr(L"快捷键已启用", L"Hotkeys Enabled")
                                                       : tr(L"快捷键已暂停", L"Hotkeys Paused");
        default:
            return selected_item() && is_gesture_catalog_id(selected_item()->id)
                ? tr(L"解锁选中动作", L"Unlock Selected Gesture") : tr(L"添加选中物品", L"Add Selected Item");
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
        for (HWND control : {search, category, item_list, quantity, souls, speed, collection_list,
                             inventory_list, inventory_quantity}) {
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
        if (message == WM_LBUTTONDBLCLK &&
            (button == window.item_previous_page || button == window.item_next_page ||
             button == window.speed_decrease || button == window.speed_increase))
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
            if (feature.description.zh) update_feature_button(i);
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
        SetWindowSubclass(search, search_input_proc, 1, reinterpret_cast<DWORD_PTR>(this));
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
        collection_list = create_control(WC_LISTVIEWW, L"", WS_TABSTOP | WS_BORDER | LVS_REPORT |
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
        collection_select_all = create_button(button_text(collection_select_all_id), collection_select_all_id);
        collection_add = create_button(button_text(collection_add_id), collection_add_id);
        set_enabled(collection_select_all, false);
        set_enabled(collection_add, false);
        update_collection_view(true);
        for (std::size_t i = 0; i < inventory_category_buttons.size(); ++i)
            inventory_category_buttons[i] = create_button(inventory_categories[i].label.get(language),
                                                           inventory_category_id + static_cast<int>(i));
        inventory_filter = create_button(button_text(inventory_filter_id), inventory_filter_id);
        inventory_clear = create_button(button_text(inventory_clear_id), inventory_clear_id);
        inventory_rare = create_button(button_text(inventory_rare_id), inventory_rare_id);
        inventory_list = create_control(WC_LISTVIEWW, L"", WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL |
                                        LVS_OWNERDATA | LVS_SHOWSELALWAYS | LVS_NOCOLUMNHEADER, inventory_list_id);
        ListView_SetExtendedListViewStyle(inventory_list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
        ListView_SetBkColor(inventory_list, surface);
        ListView_SetTextBkColor(inventory_list, surface);
        ListView_SetTextColor(inventory_list, primary);
        for (int i = 0; i <= static_cast<int>(inventory_count_columns.size()); ++i) {
            LVCOLUMNW column{};
            column.mask = LVCF_SUBITEM | LVCF_FMT;
            column.iSubItem = i;
            column.fmt = i == 0 ? LVCFMT_LEFT : LVCFMT_RIGHT;
            ListView_InsertColumn(inventory_list, i, &column);
        }
        update_inventory_headers();
        inventory_quantity = create_edit(L"1", inventory_quantity_id, 8, ES_CENTER | ES_NUMBER);
        inventory_sell = create_button(button_text(inventory_sell_id), inventory_sell_id);
        inventory_bulk_item = create_button(button_text(inventory_bulk_item_id), inventory_bulk_item_id);
        inventory_names.reserve(item_catalog.size());
        for (const auto& item : item_catalog) inventory_names.push_back(&item);
        std::ranges::sort(inventory_names, {}, &Item::id);
#ifdef DS3_ITEM_TIMING
        if (item_timing::samples().enabled) {
            SetWindowSubclass(item_list, timing_paint, 1, reinterpret_cast<DWORD_PTR>(this));
            SetWindowSubclass(item_receipt, timing_paint, 1, reinterpret_cast<DWORD_PTR>(this));
        }
#endif
        souls = create_edit(L"100000", souls_id, numeric_input_limit, ES_CENTER);
        speed_decrease = create_button(button_text(speed_decrease_id), speed_decrease_id);
        speed = create_edit(L"2.5", speed_id, numeric_input_limit, ES_CENTER);
        speed_increase = create_button(button_text(speed_increase_id), speed_increase_id);
        apply_fonts();
        layout();
        update_catalog();
        sync_app_view(app.can_grant(), app.can_grant_gesture(), app.grant_pending());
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
                          collection_groups.size() + inventory_category_buttons.size() + 24);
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
            if (feature.action == Action::speed) {
                constexpr int step_width = 22, gap = 2;
                move(speed_decrease, hotkey_x, y, step_width, 22, visible);
                move(speed, hotkey_x + step_width + gap, y, hotkey_width - 2 * (step_width + gap), 22, visible);
                move(speed_increase, hotkey_x + hotkey_width - step_width, y, step_width, 22, visible);
            }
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
        move(collection_list, detail_left, 211, detail_width, h - 364, collections_page);
        constexpr int selection_gap = 8;
        const int collection_action_width = std::min(collection_add_width, (detail_width - selection_gap) * 55 / 100);
        const int collection_select_width = std::min(150, detail_width - selection_gap - collection_action_width);
        const int collection_action_left = w - 26 - collection_action_width;
        move(collection_select_all, collection_action_left - selection_gap - collection_select_width, h - 147,
             collection_select_width, 34, collections_page);
        move(collection_add, collection_action_left, h - 147, collection_action_width, 34, collections_page);
        const bool inventory_page = page == Page::inventory;
        const bool reviewing = !inventory_batch.empty();
        constexpr int category_gap = 5;
        constexpr int extra_weapon_width = 16;
        const int tag_count = static_cast<int>(inventory_category_buttons.size());
        const int tag_space = item_width - inventory_category_label_width - extra_weapon_width - (tag_count - 1) * category_gap;
        int tag_x = content + inventory_category_label_width;
        for (int i = 0; i < tag_count; ++i) {
            const int tag_width = (i + 1) * tag_space / tag_count - i * tag_space / tag_count +
                                  (inventory_categories[i].category == SaleCategory::weapons ? extra_weapon_width : 0);
            move(inventory_category_buttons[i], tag_x, 141, tag_width, 30, inventory_page);
            tag_x += tag_width + category_gap;
        }
        move(inventory_rare, w - 482, 177, 190, 29, inventory_page);
        move(inventory_clear, w - 284, 177, 112, 29, inventory_page);
        move(inventory_filter, w - 164, 177, 138, 29, inventory_page);
        move(inventory_list, content, 241, item_width, h - 365, inventory_page);
        move(inventory_quantity, w - 234, h - 110, 54, 29, inventory_page && !reviewing, inventory_page);
        move(inventory_bulk_item, w - 288, h - 112, 108, 33, inventory_page && reviewing, inventory_page);
        move(inventory_sell, w - 171, h - 114, 145, 37, inventory_page);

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
        if (inventory_page) {
            const auto widths = inventory_column_widths();
            for (int i = 0; i < static_cast<int>(widths.size()); ++i)
                if (ListView_GetColumnWidth(inventory_list, i) != widths[i])
                    ListView_SetColumnWidth(inventory_list, i, widths[i]);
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

    void paint(HDC dc) {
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
            const RECT receipt_area = collection_receipt_bounds();
            if (grant_from_collection && !item_receipt_message.empty() && RectVisible(dc, &receipt_area)) {
                std::wstring receipt = item_receipt_message.get(language);
                if (receipt_item) receipt.append(L"  ·  ").append(display_name(*receipt_item, language));
                text(dc, receipt, receipt_area, small, receipt_ok ? live : accent);
                receipt_painted();
            }
        } else if (page == Page::inventory) {
            paint_inventory(dc, content, w, h);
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
            const auto* description = feature.description.get(language);
            text(dc, feature.label.get(language), {rect.left + sx(12), rect.top + sx(4), right,
                                    waiting || description ? rect.top + sx(27) : rect.bottom - sx(4)},
                 regular, disabled ? secondary : primary);
            if (description)
                text(dc, description, {rect.left + sx(12), rect.top + sx(25), right, rect.bottom - sx(4)},
                     small, disabled ? muted : secondary);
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
        } else if (id >= inventory_category_id && id < inventory_category_id + static_cast<int>(inventory_category_buttons.size())) {
            const auto& tag = inventory_categories[id - inventory_category_id];
            const bool active = !inventory_batch.empty() && inventory_scope == tag.category;
            fill(dc, rect, active ? accent_surface : hovered || pressed ? surface_hover : surface);
            stroke(dc, rect, active ? accent : line_color);
            text(dc, tag.label.get(language), rect, language == Language::en ? small : regular,
                 disabled ? muted : active ? accent : primary, DT_CENTER);
        } else if (id == inventory_rare_id) {
            fill(dc, rect, inventory_include_rare ? accent_surface : hovered ? surface_hover : surface);
            stroke(dc, rect, inventory_include_rare ? accent : line_color);
            const LONG x = rect.left + sx(10);
            const LONG y = rect.top + (rect.bottom - rect.top - sx(14)) / 2;
            const RECT indicator{x, y, x + sx(14), y + sx(14)};
            stroke(dc, indicator, inventory_include_rare ? accent : muted);
            if (inventory_include_rare)
                text(dc, L"✓", indicator, small, accent, DT_CENTER);
            text(dc, tr(L"包括稀有武器和盾牌", L"Rare Weapons & Shields"),
                 {rect.left + sx(32), rect.top, rect.right - sx(8), rect.bottom},
                 language == Language::en ? small : regular, disabled ? muted : primary);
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
            const wchar_t* label = id == speed_decrease_id ? L"−" : id == speed_increase_id ? L"+" : button_text(id);
            fill(dc, rect, disabled ? surface : hovered || pressed ? accent : accent_surface);
            stroke(dc, rect, disabled ? line_color : accent);
            const bool pager = id == item_previous_page_id || id == item_next_page_id;
            const bool collection_action = id == collection_add_id || id == collection_select_all_id;
            const bool inventory_action = id == inventory_clear_id || id == inventory_filter_id || id == inventory_bulk_item_id;
            text(dc, label, rect, (pager || collection_action || inventory_action) && language == Language::en ? small : regular,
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

    std::optional<std::size_t> collection_entry_at(int row) const {
        if (row < 0 || static_cast<std::size_t>(row) >= collection_rows.size()) return {};
        return collection_rows[static_cast<std::size_t>(row)];
    }

    CollectionEntries collection_selection() const {
        CollectionEntries selected;
        const auto count = static_cast<std::size_t>(ListView_GetSelectedCount(collection_list));
        if (!count) return selected;
        if (count == collection_rows.size()) {
            for (const auto entry : collection_rows) selected.set(entry);
            return selected;
        }
        for (int row = ListView_GetNextItem(collection_list, -1, LVNI_SELECTED); row >= 0;
             row = ListView_GetNextItem(collection_list, row, LVNI_SELECTED)) {
            if (const auto entry = collection_entry_at(row)) selected.set(*entry);
        }
        return selected;
    }

    const Item* collection_grant_item(const CollectionGrant& target) const {
        const auto id = collection_grant_id(target.group, target.entry);
        return id ? catalog_item_by_id(*id) : nullptr;
    }

    CollectionEntries missing_collection_entries() const {
        CollectionEntries missing;
        if (!collection_progress || !collection_progress->character_generation) return missing;
        const auto* obtained = collection_result(selected_collection);
        if (!obtained) return missing;
        const auto group = static_cast<Collection>(selected_collection);
        for (const auto entry : collection_rows) {
            if (!obtained->test(entry) && collection_grant_item({group, entry, *collection_progress->character_generation}))
                missing.set(entry);
        }
        return missing;
    }

    bool gesture_collection_complete() const {
        if (selected_collection != collection_index(Collection::gestures)) return false;
        const auto* obtained = collection_result(selected_collection);
        return obtained && obtained->count() == collections[selected_collection].entries.size();
    }

    bool can_submit_gesture_sync() const {
        return gesture_collection_complete() && collection_progress->character_generation &&
               !grant_busy() && !close_after_work && (can_grant_gesture || !previous_status.writable);
    }

    const wchar_t* collection_action_label() const {
        if (gesture_collection_complete()) return tr(L"同步动作记录", L"Sync Gesture Records");
        if (selected_collection == collection_index(Collection::gestures)) return tr(L"解锁所选动作", L"Unlock Gestures");
        if (selected_collection == collection_index(Collection::infusions)) return tr(L"添加所选宝石", L"Add Gems");
        return tr(L"添加所选缺项", L"Add Selected");
    }

    RECT collection_receipt_bounds() const {
        constexpr int content = rail_width + 26;
        return bounds(content, height() - 109, width() - content - 26, 25);
    }

    void invalidate_collection_receipt() const {
        if (page != Page::collections) return;
        const RECT area = collection_receipt_bounds();
        InvalidateRect(hwnd, &area, FALSE);
    }

    bool can_submit_collection_grants(const CollectionEntries& selected) const {
        if (grant_busy() || close_after_work || selected.none()) return false;
        if (!previous_status.writable) return true;
        const auto first = std::ranges::find_if(collection_rows, [&](std::size_t entry) { return selected.test(entry); });
        if (first == collection_rows.end() || !collection_progress || !collection_progress->character_generation) return false;
        const auto* item = collection_grant_item(
            {static_cast<Collection>(selected_collection), *first, *collection_progress->character_generation});
        return item && grant_available_for(*item);
    }

    void update_collection_grant() {
        if (page != Page::collections || !collection_add) return;
        const auto missing = missing_collection_entries();
        const auto selected = collection_selection();
        const auto chosen = selected & missing;
        collection_clear_selection = selected.any() && chosen == missing;
        collection_add_caption = collection_action_label();
        if (chosen.any()) {
            collection_add_caption.append(tr(L"（", L" (")).append(std::to_wstring(chosen.count())).append(tr(L"）", L")"));
        }
        for (const int id : {collection_add_id, collection_select_all_id}) {
            const HWND button = GetDlgItem(hwnd, id);
            const auto* label = button_text(id);
            if (input_value(button) == label) continue;
            SetWindowTextW(button, label);
            InvalidateRect(button, nullptr, FALSE);
        }
        set_enabled(collection_select_all, !close_after_work && (missing.any() || selected.any()));
        set_enabled(collection_add, gesture_collection_complete() ? can_submit_gesture_sync()
                                                                  : can_submit_collection_grants(chosen));
    }

    void toggle_collection_selection() {
        if (page != Page::collections || close_after_work || collection_updating) return;
        const auto missing = missing_collection_entries();
        const auto selected = collection_selection();
        const bool clear = selected.any() && (selected & missing) == missing;
        if (missing.none() && !clear) return;
        collection_updating = true;
        if (clear) {
            ListView_SetItemState(collection_list, -1, 0, LVIS_SELECTED);
        } else if (missing.count() == collection_rows.size()) {
            ListView_SetItemState(collection_list, -1, LVIS_SELECTED, LVIS_SELECTED);
        } else {
            ListView_SetItemState(collection_list, -1, 0, LVIS_SELECTED);
            for (std::size_t row = 0; row < collection_rows.size(); ++row) {
                if (missing.test(collection_rows[row]))
                    ListView_SetItemState(collection_list, static_cast<int>(row), LVIS_SELECTED, LVIS_SELECTED);
            }
        }
        collection_updating = false;
        update_collection_grant();
    }

    void grant_selected_collection() {
        if (page != Page::collections || !collection_progress || !collection_progress->character_generation) return;
        if (gesture_collection_complete()) {
            if (!can_submit_gesture_sync()) return;
            submit_collection_action([generation = *collection_progress->character_generation](App& application) {
                return application.sync_gesture_records(generation);
            }, {L"正在同步动作记录…", L"Syncing gesture records…"},
               {L"无法启动动作记录同步，请重试。", L"Could not start the gesture sync. Try again."});
            return;
        }
        const auto selected = collection_selection() & missing_collection_entries();
        if (!can_submit_collection_grants(selected)) return;
        const auto group = static_cast<Collection>(selected_collection);
        std::vector<CollectionGrant> grants;
        grants.reserve(selected.count());
        for (const auto entry : collection_rows) {
            if (selected.test(entry)) grants.push_back({group, entry, *collection_progress->character_generation});
        }
        submit_collection_action([targets = std::move(grants)](App& application) mutable {
            return application.grant_collection(std::move(targets));
        }, {L"正在提交选中的收集缺项…", L"Submitting selected collection entries…"},
           {L"无法开始批量添加，请重试。", L"Could not start the batch. Try again."});
    }

    const wchar_t* collection_note() const {
        if (!collection_progress)
            return tr(L"载入游戏角色后可查看缺项。", L"Load a character to identify missing entries.");
        if (!collection_result(selected_collection))
            return tr(L"该项数据暂未读到，正在重试。", L"This collection could not be read. Retrying shortly.");
        if (selected_collection == collection_index(Collection::infusions))
            return tr(L"拿到宝石后，在铁匠处完成对应质变才计入成就。",
                      L"Use the gem at a blacksmith to complete the infusion and advance the achievement.");
        if (gesture_collection_complete())
            return tr(L"动作已集齐。同步记录后，可在 Steam 核对成就状态。",
                      L"All gestures collected. After syncing, check the achievement in Steam.");
        if (selected_collection == collection_index(Collection::gestures))
            return tr(L"按当前角色已解锁的动作统计。", L"Uses the current character's unlocked gestures.");
        return tr(L"按当前角色的随身背包与库存箱统计。", L"Counts the current character's inventory and storage box.");
    }

    void update_collection_view(bool reset_rows = false, bool refresh_labels = false) {
        for (std::size_t i = 0; i < collections.size(); ++i) {
            const auto& definition = collections[i];
            const auto* obtained = collection_result(i);
            std::wstring count = obtained ? std::to_wstring(obtained->count()) : L"—";
            count += L" / " + std::to_wstring(definition.entries.size());
            if (reset_rows || refresh_labels || collection_counts[i] != count) {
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
        const auto old_selection = reset_rows ? CollectionEntries{} : collection_selection();
        const auto prior_selection = obtained && !refresh_labels ? old_selection & ~*obtained : old_selection;
        if (reset_rows || rows != collection_rows || prior_selection != old_selection) {
            const auto prior_focus = reset_rows ? std::nullopt
                : collection_entry_at(ListView_GetNextItem(collection_list, -1, LVNI_FOCUSED));
            const auto old_size = collection_rows.size();
            collection_updating = true;
            ListView_SetItemState(collection_list, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
            collection_rows = std::move(rows);
            if (old_size != collection_rows.size())
                ListView_SetItemCountEx(collection_list, static_cast<int>(collection_rows.size()),
                                        LVSICF_NOINVALIDATEALL | LVSICF_NOSCROLL);
            for (std::size_t row = 0; row < collection_rows.size(); ++row) {
                const auto entry = collection_rows[row];
                UINT state = prior_selection.test(entry) ? LVIS_SELECTED : 0;
                if (prior_focus == entry) state |= LVIS_FOCUSED;
                if (state) ListView_SetItemState(collection_list, static_cast<int>(row), state, LVIS_SELECTED | LVIS_FOCUSED);
            }
            if (reset_rows && !collection_rows.empty()) ListView_EnsureVisible(collection_list, 0, FALSE);
            collection_updating = false;
        }
        update_collection_grant();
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

    std::array<const wchar_t*, 6> inventory_column_names() const {
        return {tr(L"物品", L"Item"), tr(L"持有", L"Owned"), tr(L"已装备", L"Equipped"),
                tr(L"可出售", L"Sellable"), tr(L"单价（魂）", L"Souls Each"), tr(L"已选", L"Selected")};
    }

    std::array<int, 6> inventory_column_widths() const {
        constexpr int narrow = std::accumulate(inventory_count_columns.begin(), inventory_count_columns.end(), 0);
        const int scrollbar = GetSystemMetricsForDpi(SM_CXVSCROLL, dpi);
        return {sx(width() - rail_width - 52 - narrow) - scrollbar - sx(4), sx(inventory_count_columns[0]),
                sx(inventory_count_columns[1]), sx(inventory_count_columns[2]), sx(inventory_count_columns[3]),
                sx(inventory_count_columns[4])};
    }

    void update_inventory_headers() {
        const auto labels = inventory_column_names();
        for (int i = 0; i < static_cast<int>(labels.size()); ++i) {
            LVCOLUMNW column{};
            column.mask = LVCF_TEXT;
            column.pszText = const_cast<wchar_t*>(labels[i]);
            ListView_SetColumn(inventory_list, i, &column);
        }
    }

    const InventoryGroup* inventory_row(int row) const {
        if (!inventory_view || row < 0 || static_cast<std::size_t>(row) >= inventory_rows.size()) return nullptr;
        return &inventory_view->rows[inventory_rows[static_cast<std::size_t>(row)]];
    }

    const InventoryGroup* selected_inventory() const {
        return inventory_row(ListView_GetNextItem(inventory_list, -1, LVNI_SELECTED));
    }

    std::optional<std::uint32_t> selected_inventory_id() const {
        const auto* selected = selected_inventory();
        return selected ? std::make_optional(selected->id) : std::nullopt;
    }

    const SaleLine* inventory_batch_line(std::uint32_t id) const {
        const auto line = std::ranges::lower_bound(inventory_batch, id, {}, [](const SaleLine& entry) { return entry.item.id; });
        return line != inventory_batch.end() && line->item.id == id ? &*line : nullptr;
    }

    const Item* catalog_item_by_id(std::uint32_t id) const {
        const auto item = std::ranges::lower_bound(inventory_names, id, {}, &Item::id);
        return item != inventory_names.end() && (*item)->id == id ? *item : nullptr;
    }

    std::wstring inventory_name(std::uint32_t id) const {
        if (const auto* item = catalog_item_by_id(id)) return std::wstring(display_name(*item, language));
        // Only the last two digits encode reinforcement. Keep the infusion in the lookup ID.
        const auto level = id % 100;
        if (sale_category(id) == SaleCategory::weapons && level >= 1 && level <= 10) {
            if (const auto* base = catalog_item_by_id(id - level))
                return std::wstring(display_name(*base, language)) + L" +" + std::to_wstring(level);
        }
        wchar_t label[14]{};
        std::swprintf(label, std::size(label), L"ID %08X", static_cast<unsigned>(id));
        return label;
    }

    std::wstring inventory_name(const InventoryGroup& item) const {
        auto name = inventory_name(item.id);
        if (item.rarity == WeaponRarity::rare) name += tr(L"（稀有）", L" (Rare)");
        return name;
    }

    unsigned inventory_amount(const InventoryGroup* selected) const {
        if (!selected || !selected->sellable || selected->price <= 0) return 0;
        const auto amount = read_number(inventory_quantity, true);
        if (!amount || *amount < 1 || *amount > selected->sellable) return 0;
        return static_cast<unsigned>(*amount);
    }

    void update_inventory_controls() {
        if (!inventory_sell || page != Page::inventory) return;
        const auto* selected = selected_inventory();
        const bool reviewing = !inventory_batch.empty();
        const bool editing = !inventory_submitting && !close_after_work;
        set_enabled(inventory_filter, inventory_view.has_value());
        for (HWND button : inventory_category_buttons) set_enabled(button, editing && inventory_view.has_value());
        set_enabled(inventory_clear, editing && reviewing);
        set_enabled(inventory_rare, editing);
        set_enabled(inventory_quantity, editing && can_sell && selected && selected->sellable);
        set_enabled(inventory_bulk_item, editing && selected && (inventory_batch_line(selected->id) ||
                                                                can_bulk_select(*selected, inventory_include_rare, inventory_scope)));
        set_enabled(inventory_sell, editing && can_sell && (reviewing || inventory_amount(selected)));
        for (const auto& [control, visible] : {std::pair{inventory_quantity, !reviewing},
                                              std::pair{inventory_bulk_item, reviewing}}) {
            const bool shown = (GetWindowLongPtrW(control, GWL_STYLE) & WS_VISIBLE) != 0;
            if (shown != visible) ShowWindow(control, visible ? SW_SHOWNA : SW_HIDE);
        }
        for (int id : {inventory_filter_id, inventory_clear_id, inventory_rare_id, inventory_sell_id,
                       inventory_bulk_item_id}) {
            const auto label = button_text(id);
            const HWND control = GetDlgItem(hwnd, id);
            if (input_value(control) != label) SetWindowTextW(control, label);
        }
        const int content = rail_width + 26;
        const RECT top = bounds(content, 177, width() - content - 26, 29);
        const RECT bottom = bounds(content, height() - 122, width() - content - 26, 76);
        InvalidateRect(hwnd, &top, FALSE);
        InvalidateRect(hwnd, &bottom, FALSE);
    }

    void rebuild_inventory_rows(std::optional<std::uint32_t> selected_id, bool reveal_selection = false) {
        inventory_updating = true;
        const auto old_size = inventory_rows.size();
        const int old_selection = ListView_GetNextItem(inventory_list, -1, LVNI_SELECTED);
        ListView_SetItemState(inventory_list, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
        inventory_rows.clear();
        int selected_row = -1;
        if (inventory_view) {
            inventory_rows.reserve(inventory_view->rows.size());
            for (std::size_t i = 0; i < inventory_view->rows.size(); ++i) {
                const auto& item = inventory_view->rows[i];
                if (inventory_batch.empty() && inventory_sellable_only && !item.sellable) continue;
                if (!inventory_batch.empty() && inventory_review_batch && !inventory_batch_line(item.id)) continue;
                if (selected_id == item.id) selected_row = static_cast<int>(inventory_rows.size());
                inventory_rows.push_back(i);
            }
        }
        if (inventory_rows.size() != old_size)
            ListView_SetItemCountEx(inventory_list, static_cast<int>(inventory_rows.size()),
                                   LVSICF_NOINVALIDATEALL | LVSICF_NOSCROLL);
        if (selected_row >= 0) {
            ListView_SetItemState(inventory_list, selected_row, LVIS_SELECTED, LVIS_SELECTED);
        } else {
            set_input_value(inventory_quantity, 1, true);
        }
        if (reveal_selection && !inventory_rows.empty()) {
            const int row = selected_row >= 0 ? selected_row
                : std::clamp(old_selection, 0, static_cast<int>(inventory_rows.size()) - 1);
            ListView_EnsureVisible(inventory_list, row, FALSE);
        }
        inventory_updating = false;
        InvalidateRect(inventory_list, nullptr, FALSE);
        update_inventory_controls();
    }

    void refresh_inventory_batch() {
        if (inventory_batch.empty()) {
            inventory_review_batch = false;
            inventory_scope = SaleCategory::all;
        }
        inventory_batch_totals = sale_totals(inventory_batch);
        for (HWND button : inventory_category_buttons) InvalidateRect(button, nullptr, FALSE);
        // Clearing the last line must not arm a single-item sale on the old row.
        rebuild_inventory_rows(inventory_batch.empty() ? std::nullopt : selected_inventory_id(), true);
    }

    void select_inventory_extras(SaleCategory scope) {
        if (!inventory_view || inventory_submitting || close_after_work) return;
        inventory_batch = bulk_sale_lines(inventory_view->rows, inventory_include_rare, scope);
        inventory_scope = scope;
        inventory_review_batch = !inventory_batch.empty();
        inventory_no_matches = inventory_batch.empty();
        refresh_inventory_batch();
    }

    void clear_inventory_selection() {
        if (inventory_submitting || close_after_work) return;
        inventory_batch.clear();
        inventory_no_matches = false;
        refresh_inventory_batch();
    }

    void toggle_inventory_rare() {
        if (inventory_submitting || close_after_work) return;
        inventory_include_rare = !inventory_include_rare;
        inventory_no_matches = false;
        if (inventory_view && !inventory_batch.empty() &&
            (inventory_scope == SaleCategory::all || has_rare_variants(inventory_scope))) {
            if (inventory_include_rare) {
                for (const auto& item : inventory_view->rows)
                    if (item.rarity == WeaponRarity::rare && has_rare_variants(sale_category(item)) &&
                        can_bulk_select(item, true, inventory_scope))
                        inventory_batch.push_back({item, item.sellable});
                std::ranges::sort(inventory_batch, {}, [](const SaleLine& line) { return line.item.id; });
            } else {
                std::erase_if(inventory_batch, [](const SaleLine& line) {
                    return has_rare_variants(sale_category(line.item)) && line.item.rarity == WeaponRarity::rare;
                });
            }
            refresh_inventory_batch();
        } else {
            update_inventory_controls();
        }
        InvalidateRect(inventory_rare, nullptr, FALSE);
    }

    void toggle_inventory_batch_item() {
        const auto* item = selected_inventory();
        if (!item || inventory_batch.empty() || inventory_submitting || close_after_work) return;
        const auto line = std::ranges::lower_bound(inventory_batch, item->id, {}, [](const SaleLine& entry) { return entry.item.id; });
        if (line != inventory_batch.end() && line->item.id == item->id) inventory_batch.erase(line);
        else if (can_bulk_select(*item, inventory_include_rare, inventory_scope)) inventory_batch.insert(line, {*item, item->sellable});
        refresh_inventory_batch();
    }

    void show_inventory(std::optional<InventoryView> view) {
        if (inventory_view == view) return;
        inventory_no_matches = false;
        const bool same_owner = view && inventory_view && view->owner == inventory_view->owner;
        const auto selected = same_owner ? selected_inventory_id() : std::nullopt;
        const bool matches = same_owner && std::ranges::all_of(inventory_batch, [&](const SaleLine& line) {
            const auto current = std::ranges::lower_bound(view->rows, line.item.id, {}, &InventoryGroup::id);
            return current != view->rows.end() && *current == line.item;
        });
        if (!inventory_batch.empty() && !matches) {
            inventory_batch.clear();
            inventory_batch_totals = {};
            inventory_review_batch = false;
            inventory_scope = SaleCategory::all;
            for (HWND button : inventory_category_buttons) InvalidateRect(button, nullptr, FALSE);
            show_sale_receipt({false, {L"背包已变化，请重新选择要出售的物品。",
                                      L"Inventory changed. Select the items again."}});
        }
        inventory_view = std::move(view);
        rebuild_inventory_rows(matches ? selected : std::nullopt);
    }

    void paint_inventory(HDC dc, int content, int w, int h) const {
        const auto count = std::to_wstring(inventory_rows.size());
        text(dc, tr(L"一键选重复", L"Select extras"), bounds(content, 141, inventory_category_label_width - 4, 30),
             language == Language::en ? small : regular, secondary);
        const std::wstring summary = !inventory_view ? tr(L"请载入角色", L"Load a character")
            : inventory_review_batch ? count + tr(L" 种已选物品", inventory_rows.size() == 1 ? L" selected type" : L" selected types")
                                     : count + tr(L" 种物品", inventory_rows.size() == 1 ? L" item type" : L" item types");
        text(dc, summary, bounds(content, 177, w - content - 490, 29), small, secondary);
        const RECT header = bounds(content, 213, w - content - 26, 28);
        fill(dc, header, rail);
        stroke(dc, header, line_color);
        const auto labels = inventory_column_names();
        const auto widths = inventory_column_widths();
        LONG x = header.left;
        for (std::size_t i = 0; i < labels.size(); ++i) {
            text(dc, labels[i], {x + sx(6), header.top, x + widths[i] - sx(5), header.bottom},
                 small, secondary, i == 0 ? DT_LEFT : DT_RIGHT);
            x += widths[i];
        }
        const auto* item = selected_inventory();
        const bool reviewing = !inventory_batch.empty();
        const auto amount = reviewing ? 0 : inventory_amount(item);
        std::wstring hint;
        if (reviewing) {
            const auto count = std::to_wstring(inventory_batch_totals.quantity);
            const auto souls = std::to_wstring(inventory_batch_totals.souls);
            hint = language == Language::en ? count + L" selected · " + souls + L" souls"
                                            : L"已选 " + count + L" 件 · 预计 " + souls + L" 魂";
            if (!previous_status.writable)
                hint += previous_status.armed ? tr(L"（等待角色就绪）", L" (waiting for character)")
                                              : tr(L"（待启用修改）", L" (enable mods to sell)");
        } else if (item && item->sellable && !previous_status.writable)
            hint = previous_status.armed ? tr(L"离线角色就绪后可出售", L"Waiting for an offline character")
                                         : tr(L"启用离线修改后可出售", L"Enable Offline Mods to sell");
        else if (amount) {
            const auto total = std::to_wstring(static_cast<std::int64_t>(item->price) * amount);
            hint = tr(L"预计获得 ", L"Estimated: ") + total + tr(L" 魂", L" souls");
        } else if (item && item->sellable) {
            hint = tr(L"请输入 1 至 ", L"Enter a quantity from 1 to ") + std::to_wstring(item->sellable);
        } else if (!item && inventory_no_matches) {
            hint = tr(L"该类别下没有可售的重复物品", L"No sellable extras in this category");
        } else if (inventory_view) {
            hint = item ? tr(L"此物品没有可售的重复件", L"No sellable extras for this item")
                        : tr(L"选择要出售的重复物品", L"Select extra items to sell");
        }
        text(dc, hint, bounds(content, h - 112, w - content - 297, 33), reviewing ? small : regular,
             reviewing || amount ? primary : muted);
        if (!reviewing) text(dc, tr(L"数量", L"Qty"), bounds(w - 279, h - 112, 38, 33), small, secondary);
        text(dc, inventory_receipt.get(language), bounds(content, h - 75, w - content - 26, 24),
             small, inventory_receipt_ok ? live : accent);
    }

    void show_sale_receipt(const Result& result) {
        inventory_receipt = result.message;
        inventory_receipt_ok = result.ok;
        update_inventory_controls();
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
        update_collection_grant();
        if (page != Page::items) return;
        const Item* item = selected_item();
        const bool selection_current = !filter_pending && !queued_item_page && item;
        const auto label = button_text(grant_id);
        if (input_value(grant) != label) {
            SetWindowTextW(grant, label);
            InvalidateRect(grant, nullptr, FALSE);
        }
        set_enabled(quantity, selection_current && item_accepts_quantity(item->id));
        set_enabled(grant, selection_current && (grant_available_for(*item) || !previous_status.writable) && !grant_busy() &&
                           !close_after_work);
    }

    bool grant_busy() const { return grant_request.has_value() || collection_grant_queued || grant_readback_pending; }

    bool grant_available_for(const Item& item) const {
        return is_gesture_catalog_id(item.id) ? can_grant_gesture : can_grant;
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

    static LRESULT CALLBACK search_input_proc(HWND control, UINT message, WPARAM wparam, LPARAM lparam,
                                               UINT_PTR id, DWORD_PTR reference) {
        auto& window = *reinterpret_cast<Window*>(reference);
        if (message == WM_NCDESTROY) RemoveWindowSubclass(control, search_input_proc, id);
        if (message == WM_IME_STARTCOMPOSITION) {
            window.search_composing = true;
            KillTimer(window.hwnd, item_filter_timer);
            window.defer_item_filter(item_timing::now());
        }
        const auto result = DefSubclassProc(control, message, wparam, lparam);
        if (message == WM_IME_ENDCOMPOSITION && std::exchange(window.search_composing, false))
            window.defer_item_filter(item_timing::now(), true);
        return result;
    }

    void defer_item_filter(item_timing::Time input, bool resume = false) {
        filter_input = input;
        const bool newly_pending = !filter_pending;
        if (newly_pending) {
            cancel_item_scroll();
            filter_pending = true;
            cancel_item_page();
            clear_item_selection();
            publish_accessible_view();
            update_item_pager();
            update_grant();
        }
        if ((newly_pending || resume) && !moving_or_sizing && !search_composing &&
            !SetTimer(hwnd, item_filter_timer, item_filter_delay_ms, nullptr))
            filter_items(ItemFilter::search, input);
        item_timing::mark("search.input_feedback", input);
    }

    void filter_items(ItemFilter trigger = ItemFilter::initial, item_timing::Time input_time = {}) {
        if (search_composing) return;
        cancel_item_scroll();
        KillTimer(hwnd, item_filter_timer);
        cancel_item_page();
        if (trigger == ItemFilter::search) item_timing::mark("search.debounce", input_time);
        const auto scan_start = item_timing::now();
        const int selected = static_cast<int>(SendMessageW(category, CB_GETCURSEL, 0, 0));
        const auto query = make_catalog_search_query(input_value(search));
        next_filtered.clear();
        for (std::size_t i = 0; i < catalog_rows.size(); ++i) {
            const auto& row = catalog_rows[i];
            if (selected > 0 && row.category_index != selected) continue;
            if (!catalog_matches(row.search_key, query)) continue;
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
            const auto native_id = is_gesture_catalog_id(item.id) ? item.id & 0xffffu : item.id;
            const auto id = item_hex(native_id);
            const auto hex_search = std::wstring(L"0x") + id.data();
            const auto decimal_search = std::to_wstring(native_id);
            const auto ammo_alias = item.category == L"Ammunition" ? L"Arrows and Bolts" : L"";
            // Players also use 余烬 for the consumable that this game calls 余火.
            const auto ember_alias = item.id == 0x400001f4 ? L"余烬" : L"";
            auto key = make_catalog_search_key({item.name_en, item.name_zh, category_zh, category_en, item.category,
                                                hex_search, decimal_search, ammo_alias, ember_alias});
            catalog_rows.push_back({display_name(item, Language::zh), display_name(item, Language::en),
                                    category_zh, category_en, id, std::move(key), category_index});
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
                     reinterpret_cast<LPARAM>(tr(L"名称、拼音、分类或 ID", L"Name, pinyin, category, or ID")));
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
        if (const auto* description = features[i].description.get(language)) {
            label += tr(L"，", L", ");
            label += description;
        }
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
                             hotkey_toggle_id, apply_attributes_id, github_id, collection_filter_id,
                             inventory_filter_id, inventory_sell_id, inventory_clear_id,
                             inventory_rare_id, inventory_bulk_item_id, speed_decrease_id, speed_increase_id})
            SetDlgItemTextW(hwnd, id, button_text(id));
        for (std::size_t i = 0; i < inventory_category_buttons.size(); ++i)
            SetWindowTextW(inventory_category_buttons[i], inventory_categories[i].label.get(language));
        update_collection_view(false, true);
        update_inventory_headers();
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

    void sync_app_view(bool grant_available, bool gesture_available, bool grant_pending, item_timing::Time finished = {}) {
        const bool grant_changed = can_grant != grant_available || can_grant_gesture != gesture_available ||
                                   grant_readback_pending != grant_pending;
        can_grant = grant_available;
        can_grant_gesture = gesture_available;
        grant_readback_pending = grant_pending;
        if (const auto receipt = app.take_grant_receipt()) {
            item_timing::mark("grant.delayed.delivery", finished);
            next_collection_sample = 0;
            show_grant_receipt(*receipt, true);
        } else if (grant_from_collection && grant_pending) {
            if (auto progress = app.collection_grant_progress(); progress && *progress != item_receipt_message) {
                next_collection_sample = 0;
                show_grant_receipt({false, std::move(*progress)});
            }
        }
        const Status& status = app.status();
        const bool connection_changed = status.writable != previous_status.writable ||
                                        status.armed != previous_status.armed || status.found != previous_status.found;
        const bool status_changed = connection_changed || status.pid != previous_status.pid ||
                                    status.confirming_character != previous_status.confirming_character ||
                                    status.message != previous_status.message;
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
        // Selection, page and collection changes already refresh their own controls.
        // An unchanged poll should not walk the entire selection or re-read button labels.
        if (connection_changed || grant_changed || app_work_kind != AppWork::poll) update_grant();
        const bool sale_available = app.can_sell_inventory();
        if (std::exchange(can_sell, sale_available) != sale_available || connection_changed) update_inventory_controls();
        if (const auto receipt = app.take_sale_receipt()) show_sale_receipt(*receipt);
    }

    void report(Result result, HWND input = nullptr) {
        if (input && result.amount) set_input_value(input, *result.amount, true);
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
        invalidate_collection_receipt();
        if (grant_from_collection) {
            SetWindowTextW(item_receipt, L"");
            ShowWindow(item_receipt, SW_HIDE);
            return;
        }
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
        const UINT interval = !previous_status.found || !previous_status.armed ? idle_status_poll_ms :
                              previous_status.confirming_character ? ui_frame_ms : active_status_poll_ms;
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
        const auto inventory_sample = page == Page::inventory &&
            (kind == AppWork::sale || (kind == AppWork::poll && now >= next_inventory_sample))
            ? std::make_optional(inventory_visit) : std::nullopt;
        auto run = [application = &app, operation = std::move(operation), sample_attributes, visit, inventory_sample] {
            AppUpdate update;
            if (operation) update.result = operation(*application);
            else application->poll();
            update.grant_pending = application->grant_pending();
            update.attributes_sampled = sample_attributes;
            if (sample_attributes) update.attributes = application->read_attributes();
            update.collection_visit = visit;
            if (visit) update.collections = application->read_collections();
            update.inventory_visit = inventory_sample;
            if (inventory_sample) update.inventory = application->read_inventory();
            update.can_grant = application->can_grant();
            update.can_grant_gesture = application->can_grant_gesture();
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
        if (inventory_sample) next_inventory_sample = now + inventory_sample_ms;
        return true;
    }

    void when_app_idle(std::function<void()> command) {
        if (close_after_work) return;
        if (app_work.valid()) app_commands.push_back(std::move(command));
        else command();
    }

    void close() {
        const bool already_closing = std::exchange(close_after_work, true);
        KillTimer(hwnd, speed_step_timer);
        speed_step = SpeedStep::idle;
        app_commands.clear();
        if (!app_work.valid() || app_work_kind != AppWork::grant) grant_request.reset();
        if (!app_work.valid() || app_work_kind != AppWork::collection_grant) collection_grant_queued = false;
        if (!app_work.valid() || app_work_kind != AppWork::sale) inventory_submitting = false;
        if (!app_work.valid() || app_work_kind != AppWork::attributes) set_attribute_submission_pending(false);
        if (app_work.valid()) {
            if (!already_closing) {
                update_grant();
                update_inventory_controls();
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
            update.can_grant_gesture = app.can_grant_gesture();
            update.grant_pending = app.grant_pending();
            if (kind == AppWork::grant)
                update.result = Result{false, {L"添加结果未能确认，请先核对游戏库存。",
                                               L"Addition could not be verified. Check the in-game inventory."}};
            else if (kind == AppWork::sale)
                update.result = Result{false, {L"未能确认出售。请先核对游戏内背包和魂数。",
                                               L"The sale could not be verified. Check inventory and souls in-game."}};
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
            sync_app_view(update.can_grant, update.can_grant_gesture, update.grant_pending, update.finished);
            update_inventory_controls();
            if (update.result) report(std::move(*update.result));
            return;
        }
        if (kind == AppWork::grant) {
            const auto request = std::exchange(grant_request, std::nullopt);
            if (request && update.result) {
                next_collection_sample = 0;
                item_timing::mark("grant.completed.delivery", update.finished);
                const auto& result = *update.result;
                if (result.ok && result.amount && !filter_pending && selected_item() == request->item &&
                    input_value(quantity) == std::to_wstring(request->quantity))
                    set_input_value(quantity, *result.amount, true);
                show_grant_receipt(result, !update.grant_pending);
            }
        }
        if (kind == AppWork::collection_grant) {
            collection_grant_queued = false;
            next_collection_sample = 0;
            if (update.result && !update.grant_pending) show_grant_receipt(*update.result, true);
        }
        if (kind == AppWork::attributes) set_attribute_submission_pending(false);
        if (kind == AppWork::sale) inventory_submitting = false;
        if (close_after_work) {
            grant_request.reset();
            close();
            return;
        }
        sync_app_view(update.can_grant, update.can_grant_gesture, update.grant_pending, update.finished);
        if (update.attributes_sampled) {
            const bool refresh = kind == AppWork::attributes || feedback.reset_attributes;
            show_attributes(update.attributes, refresh && update.result && update.result->ok);
        }
        if (page == Page::collections && update.collection_visit == collection_visit &&
            update.collections != collection_progress) {
            const auto old_generation = collection_progress ? collection_progress->character_generation : std::nullopt;
            const auto new_generation = update.collections ? update.collections->character_generation : std::nullopt;
            collection_progress = std::move(update.collections);
            update_collection_view(old_generation != new_generation);
        }
        if (page == Page::inventory && update.inventory_visit == inventory_visit)
            show_inventory(std::move(update.inventory));
        if (kind == AppWork::sale && update.result) show_sale_receipt(*update.result);
        else if (update.result && kind != AppWork::grant && kind != AppWork::collection_grant)
            report(std::move(*update.result), feedback.input);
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

    bool confirm(const wchar_t* title, const wchar_t* message, const wchar_t* details = nullptr) {
        if (confirming) return false;
        const TASKDIALOG_BUTTON buttons[] = {{IDYES, tr(L"是", L"Yes")}, {IDNO, tr(L"否", L"No")}};
        TASKDIALOGCONFIG dialog{};
        dialog.cbSize = sizeof(dialog);
        dialog.hwndParent = hwnd;
        dialog.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
        dialog.pszWindowTitle = title;
        dialog.pszMainIcon = TD_WARNING_ICON;
        dialog.pszContent = message;
        dialog.pszExpandedInformation = details;
        dialog.pszCollapsedControlText = tr(L"查看明细", L"Show Details");
        dialog.pszExpandedControlText = tr(L"收起明细", L"Hide Details");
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

    void sell_selected_inventory() {
        if (!inventory_view || !can_sell || inventory_submitting || close_after_work) return;
        const bool bulk = !inventory_batch.empty();
        SaleRequest request{inventory_view->owner, inventory_batch};
        if (!bulk) {
            const auto* selected = selected_inventory();
            const auto amount = inventory_amount(selected);
            if (!amount) return;
            request.lines.push_back({*selected, amount});
        }
        const auto totals = sale_totals(request.lines);
        const auto count = std::to_wstring(totals.quantity);
        const auto total = std::to_wstring(totals.souls);
        std::wstring message;
        std::wstring details;
        if (bulk) {
            const auto types = std::to_wstring(request.lines.size());
            message = language == Language::en ? L"Sell " + count + L" items across " + types + L" types for " + total + L" souls?"
                                               : L"出售已选的 " + types + L" 种物品，共 " + count + L" 件，预计获得 " + total + L" 魂？";
            std::uint64_t stacked{};
            for (const auto& line : request.lines)
                if (!inventory_equipment(line.item.id)) stacked += line.quantity;
            if (stacked) {
                const auto units = std::to_wstring(stacked);
                message += language == Language::en
                    ? L"\n\nIncludes " + units + L" units of goods, ammunition or spells. At least one of each will remain."
                    : L"\n\n其中道具、箭矢或法术共 " + units + L" 件，每种至少保留 1 件。";
            }
            constexpr std::size_t visible_lines = 8;
            for (std::size_t i = 0; i < std::min(visible_lines, request.lines.size()); ++i) {
                const auto& line = request.lines[i];
                details += inventory_name(line.item) + L" ×" + std::to_wstring(line.quantity) + L"\n";
            }
            if (request.lines.size() > visible_lines)
                details += tr(L"完整清单可在背包页的「只看已选」中查看。",
                              L"Use Show Selected on the Inventory page to review the full list.");
        } else {
            const auto name = inventory_name(request.lines.front().item);
            message = language == Language::en ? L"Sell " + name + L" ×" + count + L" for " + total + L" souls?"
                                               : L"出售「" + name + L"」×" + count + L"，获得 " + total + L" 魂？";
        }
        if (!confirm(tr(L"确认远程出售", L"Confirm Remote Sale"), message.c_str(), bulk ? details.c_str() : nullptr)) return;
        if (close_after_work) return;
        inventory_submitting = true;
        if (bulk) {
            inventory_batch.clear();
            refresh_inventory_batch();
        }
        show_sale_receipt({true, {L"正在出售并核对背包和魂数…", L"Selling and checking inventory and souls…"}});
        when_app_idle([this, request = std::move(request)]() mutable {
            if (start_app_task(AppWork::sale, [request = std::move(request)](App& application) mutable {
                    return application.sell_inventory(std::move(request));
                }))
                return;
            inventory_submitting = false;
            show_sale_receipt({false, {L"暂时无法提交出售，请重试。", L"Unable to submit the sale. Try again."}});
        });
    }

    void apply_speed_step() {
        if (speed_step != SpeedStep::timer || close_after_work) return;
        KillTimer(hwnd, speed_step_timer);
        speed_step = SpeedStep::queued;
        when_app_idle([this] {
            speed_step = SpeedStep::idle;
            if (!app.requested(Action::speed)) return;
            const auto rate = read_number(speed, false);
            if (rate && app.update_requested_speed(*rate)) start_app_task();
        });
    }

    void step_speed(int direction) {
        if (close_after_work) return;
        const auto current = read_number(speed, false);
        if (!current) {
            SetFocus(speed);
            SendMessageW(speed, EM_SETSEL, 0, -1);
            report({false, {L"请输入有效的速度倍率。", L"Enter a valid speed multiplier."}});
            return;
        }
        const double rate = std::clamp(*current + direction * 0.1, 0.1, 10.0);
        if (rate == *current) return;
        set_input_value(speed, rate, false);
        // A queued update reads the latest displayed value when the worker becomes idle.
        if (speed_step == SpeedStep::queued) return;
        speed_step = SpeedStep::timer;
        if (!SetTimer(hwnd, speed_step_timer, 80, nullptr)) apply_speed_step();
    }

    void activate(std::size_t index, bool from_hotkey = false) {
        if (close_after_work || !availability[index]) return;
        const Feature& feature = features[index];
        const Action action = feature.action;
        if (!feature.toggle && !previous_status.writable) {
            report(previous_status.not_ready());
            return;
        }
        double value = 0;
        if (action == Action::souls_add && !normalize_input(souls, 1, 999999999, true, value)) {
            report({false, {L"请输入整数魂数量。", L"Enter a whole number of souls."}});
            return;
        }
        if (action == Action::reset_level &&
            !confirm(tr(L"重置等级", L"Reset Level"),
                     tr(L"确定将当前角色的九项属性和等级恢复到起始职业的数值？",
                        L"Reset all nine attributes and the level to this character's starting class values?")))
            return;
        const HWND input = action == Action::souls_add ? souls : nullptr;
        const auto invoked_binding = hotkeys[index];
        const bool enable = toggle_states[index] == ToggleState::off;
        when_app_idle([this, action, value, input, from_hotkey, invoked_binding, index, enable]() mutable {
            if (from_hotkey && (!hotkeys_enabled || !hotkey_context_eligible() || hotkeys[index] != invoked_binding))
                return;
            // Duplicate clicks on the same displayed switch share one intended state.
            if (features[index].toggle && app.requested(action) == enable) return;
            if (action == Action::speed && enable && !normalize_input(speed, 0.1, 10, false, value)) {
                report({false, {L"请输入有效的速度倍率。", L"Enter a valid speed multiplier."}});
                return;
            }
            start_feature([action, value](App& application) { return application.invoke(action, value); },
                          {input, action == Action::reset_level});
            if (action == Action::speed && enable && app_work.valid()) set_enabled(speed, false);
        });
    }

    void submit_attributes() {
        if (page != Page::stats || attribute_submission_pending || close_after_work || !has_attribute_draft()) return;
        if (!previous_status.writable || !attributes) {
            report(previous_status.not_ready());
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
        if (page != Page::items || filter_pending || refiltering || queued_item_page || grant_busy() || close_after_work) return;
        update_selection();
        const Item* item = selected_item();
        if (!item) return;
        double count = 1;
        if (previous_status.writable && item_accepts_quantity(item->id) &&
            !normalize_input(quantity, 1, 999, true, count)) {
            grant_from_collection = false;
            receipt_item = item;
            show_grant_receipt({false, {L"请输入整数物品数量。", L"Enter a whole number of items."}});
            return;
        }
        submit_grant(*item, static_cast<int>(count));
    }

    void submit_grant(const Item& item, int count) {
        if (grant_busy() || close_after_work) return;
        const auto clicked = item_timing::now();
        grant_from_collection = false;
        receipt_item = &item;
        if (!previous_status.writable) {
            show_grant_receipt(previous_status.not_ready());
            return;
        }
        if (!grant_available_for(item)) {
            show_grant_receipt({false, {L"当前会话暂不可提交，请稍后重试。", L"The operation is unavailable. Try again shortly."}});
            return;
        }
        grant_clicked = grant_feedback = clicked;
        grant_request = GrantRequest{&item, count, clicked};
        update_grant();
        if (is_gesture_catalog_id(item.id))
            show_grant_receipt({false, {L"正在核对动作解锁…", L"Unlocking gesture and checking progress…"}});
        else
            show_grant_receipt({false, {L"正在提交，等待库存核对…", L"Adding item, awaiting inventory verification…"}});
        when_app_idle([this] {
            if (!grant_request) return;
            const auto request = *grant_request;
            const bool ready = grant_available_for(*request.item);
            if (ready && start_app_task(AppWork::grant, [request](App& application) {
                    item_timing::mark("grant.queue", request.clicked);
                    return application.grant(*request.item, request.quantity);
                }))
                return;
            grant_request.reset();
            update_grant();
            const auto message = ready
                ? LocalizedText{L"无法启动添加操作，请重试。", L"Unable to start adding the item. Try again."}
                : LocalizedText{L"当前会话暂不可添加物品。", L"Items cannot be added in this session yet."};
            show_grant_receipt({false, message}, true);
        });
    }

    void submit_collection_action(AppOperation operation, Phrase in_progress, Phrase failed) {
        if (grant_busy() || close_after_work) return;
        grant_from_collection = true;
        receipt_item = nullptr;
        if (!previous_status.writable) {
            show_grant_receipt(previous_status.not_ready());
            return;
        }
        collection_grant_queued = true;
        grant_clicked = grant_feedback = item_timing::now();
        show_grant_receipt({false, {in_progress.zh, in_progress.en}});
        update_grant();
        when_app_idle([this, operation = std::move(operation), failed]() mutable {
            if (!collection_grant_queued) return;
            if (start_app_task(AppWork::collection_grant, std::move(operation))) return;
            collection_grant_queued = false;
            update_grant();
            show_grant_receipt({false, {failed.zh, failed.en}}, true);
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
        if (header.hwndFrom == inventory_list) {
            if (header.code == LVN_ODFINDITEMW) return -1;
            if (header.code == LVN_GETDISPINFOW) {
                auto& info = reinterpret_cast<NMLVDISPINFOW&>(header).item;
                const auto* item = inventory_row(info.iItem);
                if (item && (info.mask & LVIF_TEXT) && info.pszText && info.cchTextMax > 0) {
                    std::wstring value;
                    switch (info.iSubItem) {
                    case 0: value = inventory_name(*item); break;
                    case 1: value = std::to_wstring(item->units); break;
                    case 2: value = std::to_wstring(item->equipped); break;
                    case 3: value = std::to_wstring(item->sellable); break;
                    case 4: value = item->price >= 0 ? std::to_wstring(item->price) : L"—"; break;
                    case 5:
                        if (const auto* line = inventory_batch_line(item->id)) value = std::to_wstring(line->quantity);
                        break;
                    }
                    lstrcpynW(info.pszText, value.c_str(), info.cchTextMax);
                }
            }
            if (!inventory_updating && (header.code == LVN_ITEMCHANGED || header.code == LVN_ODSTATECHANGED)) {
                const UINT old_state = header.code == LVN_ITEMCHANGED ? reinterpret_cast<NMLISTVIEW&>(header).uOldState
                                                                    : reinterpret_cast<NMLVODSTATECHANGE&>(header).uOldState;
                const UINT new_state = header.code == LVN_ITEMCHANGED ? reinterpret_cast<NMLISTVIEW&>(header).uNewState
                                                                    : reinterpret_cast<NMLVODSTATECHANGE&>(header).uNewState;
                if ((old_state ^ new_state) & LVIS_SELECTED) {
                    inventory_no_matches = false;
                    set_input_value(inventory_quantity, 1, true);
                    update_inventory_controls();
                }
            }
            return 0;
        }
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
            if (!collection_updating && (header.code == LVN_ITEMCHANGED || header.code == LVN_ODSTATECHANGED)) {
                const UINT old_state = header.code == LVN_ITEMCHANGED ? reinterpret_cast<NMLISTVIEW&>(header).uOldState
                                                                    : reinterpret_cast<NMLVODSTATECHANGE&>(header).uOldState;
                const UINT new_state = header.code == LVN_ITEMCHANGED ? reinterpret_cast<NMLISTVIEW&>(header).uNewState
                                                                    : reinterpret_cast<NMLVODSTATECHANGE&>(header).uNewState;
                if ((old_state ^ new_state) & LVIS_SELECTED) update_collection_grant();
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
        if (id == inventory_quantity_id && code == EN_CHANGE) {
            if (!inventory_updating) update_inventory_controls();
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
            if (page == Page::inventory) {
                ++inventory_visit;
                next_inventory_sample = 0;
                show_inventory(std::nullopt);
                update_inventory_controls();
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
            if ((page == Page::stats || page == Page::collections || page == Page::inventory) &&
                !app_work.valid() && !close_after_work)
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
            update_collection_view();
        } else if (id == collection_select_all_id) {
            toggle_collection_selection();
        } else if (id == collection_add_id) {
            grant_selected_collection();
        } else if (id == inventory_filter_id && page == Page::inventory) {
            inventory_no_matches = false;
            if (inventory_batch.empty()) inventory_sellable_only = !inventory_sellable_only;
            else inventory_review_batch = !inventory_review_batch;
            rebuild_inventory_rows(selected_inventory_id(), true);
        } else if (id >= inventory_category_id && id < inventory_category_id + static_cast<int>(inventory_category_buttons.size()) &&
                   page == Page::inventory) {
            select_inventory_extras(inventory_categories[id - inventory_category_id].category);
        } else if (id == inventory_clear_id && page == Page::inventory) {
            clear_inventory_selection();
        } else if (id == inventory_rare_id && page == Page::inventory) {
            toggle_inventory_rare();
        } else if (id == inventory_bulk_item_id && page == Page::inventory) {
            toggle_inventory_batch_item();
        } else if (id == inventory_sell_id && page == Page::inventory) {
            sell_selected_inventory();
        } else if (id >= action_id && id < action_id + static_cast<int>(buttons.size())) {
            activate(static_cast<std::size_t>(id - action_id));
        } else if ((id == speed_decrease_id || id == speed_increase_id) && page == Page::resources) {
            step_speed(id == speed_increase_id ? 1 : -1);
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
            // Queue the action shown on the button, even if a previous click is still pending.
            when_app_idle([this, enable = !previous_status.armed] {
                if (enable == previous_status.armed) return;
                start_feature([enable](App& application) { return application.set_mods_enabled(enable); });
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
             window->grant_busy() || !window->app_commands.empty()))
            window->status_tick();
        if (wparam == hotkey_timer && !window->moving_or_sizing) window->read_hotkeys();
        if (wparam == item_filter_timer && window->filter_pending && !window->moving_or_sizing)
            window->filter_items(ItemFilter::search, window->filter_input);
        if (wparam == item_page_timer && !window->moving_or_sizing) window->apply_item_page();
        if (wparam == layout_timer) window->apply_pending_layout();
        if (wparam == item_wheel_timer && window->item_wheel_active) window->apply_item_wheel_scroll();
        if (wparam == item_thumb_timer && window->item_thumb_active) window->apply_item_thumb();
        if (wparam == speed_step_timer) window->apply_speed_step();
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
        KillTimer(hwnd, speed_step_timer);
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
