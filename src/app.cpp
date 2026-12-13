#include "app.hpp"
#include "action_speed.hpp"
#include "drop_lots.hpp"
#include "gesture_unlock.hpp"
#include "hit_protection.hpp"
#include "item_grant.hpp"
#include "item_timing.hpp"
#include "override_journal.hpp"
#include "process.hpp"
#include "profile.hpp"
#include "status_immunity.hpp"
#include "terrain_effects.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <initializer_list>
#include <numeric>
#include <shlobj.h>
#include <span>
#include <string_view>
#include <variant>

namespace ds3 {
namespace {

constexpr std::size_t action_count = static_cast<std::size_t>(Action::count);
constexpr std::size_t index(Action action) { return static_cast<std::size_t>(action); }
constexpr auto apply_order = [] {
    std::array<std::size_t, action_count> order{};
    std::iota(order.begin(), order.end(), 0);
    // Resume movement before potentially rebuilding an entire loot table.
    std::swap(order[index(Action::speed)], order[index(Action::drop_rate)]);
    return order;
}();
constexpr bool continuous_action(Action action) {
    return action == Action::god_mode ||
           (action >= Action::health && action <= Action::enemy_freeze && action != Action::souls_add &&
            (action < Action::position_save || action > Action::position_undo));
}
constexpr std::array god_mode_components{
    Action::terrain_immunity, Action::status_immunity, Action::stamina,
};
constexpr unsigned meter_flags_offset = 0x1c0;
constexpr std::uint8_t no_damage_mask = 0x02;
constexpr int soul_cap = 999999999;
constexpr int infinite_wallet = 99999999;
constexpr int level_max = attribute_max * static_cast<int>(attribute_count) - 89;
constexpr std::array<unsigned, attribute_count> stat_offsets{0x44, 0x48, 0x4c, 0x6c, 0x50, 0x54, 0x58, 0x5c, 0x60};
constexpr std::array<std::array<int, attribute_count>, 10> starting_stats{{
    {12,10,11,15,13,12,9,9,7}, {11,12,11,10,10,16,10,8,9}, {14,6,12,11,16,9,8,9,11},
    {12,10,9,12,12,11,8,13,11}, {10,11,10,9,9,13,10,8,14}, {10,14,11,10,10,14,11,9,10},
    {9,16,9,7,7,12,16,7,12}, {11,12,10,8,12,9,14,14,7}, {10,14,9,7,12,8,7,16,13},
    {10,10,10,10,10,10,10,10,10},
}};

struct Character {
    std::uintptr_t player{}, attributes{}, stats{}, resist{}, physics{}, behavior{};
    bool valid() const { return player && attributes && stats && resist && physics; }
    bool operator==(const Character&) const = default;
};

struct Position {
    std::array<float, 3> coordinates{};
    float angle{};
    std::uint32_t block{};
    int ceremony{};
    std::uintptr_t player{}, attributes{};
};

struct AttributeEdit {
    unsigned offset;
    int original, desired;
};

using LevelStats = std::array<int, stat_offsets.size() + 1>;

int level_from_stats(const LevelStats& stats) {
    return std::accumulate(stats.begin(), stats.end() - 1, -89);
}

struct PendingGestureSync {
    std::uint64_t character_generation;
};

struct PendingGestureBatch {
    std::uint64_t character_generation;
    GestureRecords before;
    std::vector<std::uint32_t> ids;
    std::size_t confirmed_unlocked{};
};

constexpr Phrase gesture_sync_confirmed{
    L"动作记录已同步。请在 Steam 核对成就状态。",
    L"Gesture records synced. Check the achievement in Steam."};
constexpr Phrase gesture_flags_unconfirmed{
    L"动作已解锁，成就记录尚待确认。集齐后可同步。",
    L"Gesture unlocked. Sync the achievement records after collecting all gestures."};
constexpr Phrase gesture_operation_busy{
    L"另一项动作操作正在进行，请等待完成。",
    L"Another gesture operation is in progress. Wait for it to finish."};

struct PendingGrant {
    Character actor;
    std::variant<InventoryCount, std::uint32_t, PendingGestureSync, PendingGestureBatch> before;
    int requested{};
    ULONGLONG check_until{};
};

struct CollectionBatchEntry {
    CollectionGrant target;
    const Item* item;
};

struct PendingCollectionBatch {
    Character actor;
    std::vector<CollectionBatchEntry> entries;
    std::size_t next{}, added{}, skipped{};
    LocalizedText stop_reason;
};

Result gesture_batch_receipt(std::size_t requested, std::size_t unlocked, std::size_t already,
                             std::optional<bool> flags_confirmed) {
    if (unlocked > requested || already > requested - unlocked)
        return {false, {L"动作批量结果异常，请核对当前角色的动作记录。",
                        L"The gesture batch returned inconsistent counts. Check the character's gesture records."}};
    const auto count = std::to_wstring(unlocked);
    const auto total = std::to_wstring(requested);
    LocalizedText message{L"已解锁 " + count + L" / " + total, L"Unlocked " + count + L" / " + total};
    if (already) {
        const auto known = std::to_wstring(already);
        message.zh += L" · 已学会 " + known;
        message.en += L" · Already known " + known;
    }
    const auto unconfirmed = requested - unlocked - already;
    if (unconfirmed) {
        const auto missing = std::to_wstring(unconfirmed);
        message.zh += L" · 未确认 " + missing;
        message.en += L" · Unconfirmed " + missing;
    }
    if (unlocked && flags_confirmed != true) {
        message.zh += L"。集齐后可同步成就记录";
        message.en += L". Sync achievement records once all gestures are learned";
    }
    message.zh += L"。";
    message.en += L".";
    return {unconfirmed == 0, std::move(message)};
}

struct PendingSale {
    Character actor;
    SaleRequest request;
    std::vector<SaleCopy> plan;
    int wallet_before{};
    std::optional<unsigned> sold;
    ULONGLONG verify_until{};
};

bool usable_position(const Position& position) {
    return position.block && position.block != 0xffffffff && std::isfinite(position.angle) &&
           std::ranges::all_of(position.coordinates, [](float axis) { return std::isfinite(axis) && std::abs(axis) < 100000; });
}

std::wstring utf16(std::string_view str) {
    if (str.empty()) return {};
    const auto count = static_cast<int>(str.size());
    const int chars = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, str.data(), count, nullptr, 0);
    if (!chars) return {};
    std::wstring result(chars, L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, str.data(), count, result.data(), chars);
    return result;
}

std::vector<Item> load_items(HINSTANCE instance) {
    std::string_view remaining;
    {
        const item_timing::Scope timing("catalog.tsv.resource");
        const HRSRC resource = FindResourceW(instance, MAKEINTRESOURCEW(102), RT_RCDATA);
        if (!resource) return {};
        const auto* data = static_cast<const char*>(LockResource(LoadResource(instance, resource)));
        if (!data) return {};
        remaining = std::string_view(data, SizeofResource(instance, resource));
    }
    const item_timing::Scope timing("catalog.tsv.decode");
    std::vector<Item> items;
    while (!remaining.empty()) {
        const auto next = remaining.find('\n');
        auto line = remaining.substr(0, next);
        remaining.remove_prefix(next == std::string_view::npos ? remaining.size() : next + 1);
        if (line.ends_with('\r')) line.remove_suffix(1);
        std::array<std::string_view, 4> cells{};
        bool has_fields = true;
        for (std::size_t column = 0; column < 3; ++column) {
            const auto tab = line.find('\t');
            if (tab == std::string_view::npos) { has_fields = false; break; }
            cells[column] = line.substr(0, tab);
            line.remove_prefix(tab + 1);
        }
        if (!has_fields || cells[0].size() != 8 || cells[1].empty() || cells[2].empty()) continue;
        cells[3] = line;
        std::uint32_t id{};
        const auto last = cells[0].data() + cells[0].size();
        const auto parsed = std::from_chars(cells[0].data(), last, id, 16);
        if (parsed.ec == std::errc{} && parsed.ptr == last)
            items.push_back({id, utf16(cells[1]), utf16(cells[2]), utf16(cells[3])});
    }
    return items;
}

std::vector<Item> load_catalog(HINSTANCE instance) {
    auto items = load_items(instance);
    const auto gestures = collections[collection_index(Collection::gestures)].entries;
    items.reserve(items.size() + gestures.size());
    for (const auto& entry : gestures)
        items.push_back({gesture_catalog_id(entry.id), L"Gesture", entry.name.en, entry.name.zh});
    return items;
}

std::filesystem::path module_path() {
    std::wstring text(32768, L'\0');
    const auto size = GetModuleFileNameW(nullptr, text.data(), static_cast<DWORD>(text.size()));
    if (!size || size >= text.size()) return {};
    text.resize(size);
    return text;
}

Result backup_saves() {
    PWSTR path{};
    if (FAILED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &path)))
        return {false, LocalizedText{L"无法定位游戏存档。", L"Could not find the game saves."}};
    const auto source = std::filesystem::path(path) / L"DarkSoulsIII";
    CoTaskMemFree(path);

    auto trainer = module_path().parent_path();
    if (trainer.filename() == L"win-x64" && trainer.parent_path().parent_path().filename() == L"artifacts")
        trainer = trainer.parent_path().parent_path().parent_path();
    const auto backup = trainer / L"backups" / std::to_wstring(GetCurrentProcessId()) / std::to_wstring(GetTickCount64());
    std::error_code error;
    std::size_t copied{};
    for (std::filesystem::directory_iterator folder(source, error), end; !error && folder != end; folder.increment(error)) {
        if (!folder->is_directory(error) || folder->is_symlink(error) || error) continue;
        const auto input = folder->path() / L"DS30000.sl2";
        if (!std::filesystem::is_regular_file(input, error)) {
            if (error == std::errc::no_such_file_or_directory) error.clear();
            if (error) break;
            continue;
        }
        const auto output = backup / folder->path().filename() / input.filename();
        const auto modified = std::filesystem::last_write_time(input, error);
        if (error) break;
        const auto size = std::filesystem::file_size(input, error);
        if (error || !size) return {false, LocalizedText{L"存档文件尚未就绪，请稍后重试。", L"The save file is unavailable. Try again shortly."}};
        std::filesystem::create_directories(output.parent_path(), error);
        if (error || !std::filesystem::copy_file(input, output, error))
            return {false, LocalizedText{
                L"无法写入存档备份，请确认项目目录可写。",
                L"Could not write the save backup. Make sure the trainer folder is writable."}};
        const auto final_modified = std::filesystem::last_write_time(input, error);
        if (error || final_modified != modified || std::filesystem::file_size(output, error) != size || error)
            return {false, LocalizedText{
                L"拷贝存档时游戏正在保存，请稍后重试。",
                L"The game saved while the backup was being copied. Try again shortly."}};
        ++copied;
    }
    if (error || !copied)
        return {false, LocalizedText{
            L"无法备份存档。请在可写目录运行修改器，并载入已保存的角色。",
            L"Could not back up the save. Run the trainer from a writable folder and load a saved character."}};
    return {true, backup.wstring()};
}

}

std::optional<std::uint32_t> collection_grant_id(Collection group, std::size_t entry) {
    const auto index = collection_index(group);
    if (index >= collections.size() || entry >= collections[index].entries.size()) return {};
    const auto id = collections[index].entries[entry].id;
    if (group == Collection::gestures) return gesture_catalog_id(id);
    if (group == Collection::infusions) {
        constexpr std::array<std::uint32_t, 15> gems{
            0x4000044c, 0x40000456, 0x40000460, 0x4000046a, 0x40000474,
            0x4000047e, 0x40000488, 0x40000492, 0x4000049c, 0x400004a6,
            0x400004b0, 0x400004ba, 0x400004c4, 0x400004ce, 0x400004d8,
        };
        if (!id || id > gems.size()) return {};
        return gems[id - 1];
    }
    return id;
}

struct App::State {
    explicit State(HINSTANCE instance) : catalog(load_catalog(instance)) {}

    Process process;
    Status status;
    std::vector<Item> catalog;
    bool supported{}, backed_up{}, immunity_verified{}, immunity_uncertain{}, hit_protection_verified{}, speed_verified{};
    bool writer_authorized{};
    LocalizedText soul_backup_failure;
    ULONGLONG next_scan{};
    ULONGLONG next_recovery{};
    std::optional<Character> observed;
    std::uint64_t character_generation{};
    std::array<std::optional<double>, action_count> requests{};
    std::array<bool, action_count> active{};
    std::array<ULONGLONG, action_count> next_attempt{};
    OverrideJournal journal;
    StatusImmunity immunity;
    HitProtection hit_protection;
    ActionSpeed action_speed;
    bool immunity_applied{};
    std::optional<DropLots> applied_drops;
    item_timing::Time speed_resume{}, drops_resume{};
    std::uintptr_t active_terrain_table{};
    std::optional<Position> saved, undo;
    std::optional<PendingGrant> pending_grant;
    std::optional<PendingCollectionBatch> collection_batch;
    bool grant_available{}, gesture_available{};
    ULONGLONG next_grant_check{};
    ULONGLONG next_receipt{};
    std::optional<Result> grant_receipt;
    SalePrices sale_prices;
    bool sale_verified{};
    std::optional<PendingSale> pending_sale;
    ULONGLONG next_sale_check{};
    std::optional<Result> sale_receipt;

    std::uintptr_t at(std::uintptr_t offset) const { return process.base() + offset; }
    void set_status_message(Phrase message) {
        if (status.message.zh != message.zh) status.message.zh.assign(message.zh);
        if (status.message.en != message.en) status.message.en.assign(message.en);
    }
    Character character() const;
    std::optional<std::uint8_t> launch_mode() const;
    std::optional<std::uint8_t> online_flag() const;
    bool offline() const { return launch_mode() == 1 && online_flag() == 0; }
    std::optional<std::uint32_t> loading_flags() const { return process.read<std::uint32_t>(at(profile::loading_flags)); }
    bool can_write_now() const { return offline() && loading_flags() == 0; }
    bool same_loaded_actor(const Character& current) const;
    bool same_ready_actor(const Character& current) const;
    Ownership ownership(const WriteOwner& owner) const;
    bool patch_matches(profile::Patch patch, std::uint64_t expected) const;
    bool patches_match() const;
    bool grant_ready() const;
    bool grant_busy() const { return pending_grant.has_value() || collection_batch.has_value(); }
    Result grant_one(const Item& item, int quantity, const Character& current, const CollectionGrant* collection = nullptr);
    void advance_collection_batch(const Character& current);
    void accept_grant_result(Result result);
    void stop_collection_batch(Phrase reason);
    void finish_collection_batch();
    std::optional<Result> resolve_grant();
    std::optional<Result> resolve_sale();
    bool sync_immunity(const Character& current, bool enabled);
    bool apply(Action action, const Character& current, double value);
    bool apply_drop_rate(const Character& current);
    bool apply_terrain_immunity(const Character& current);
    bool apply_god_mode(const Character& current);
    void refill_meter(const Character& current, unsigned offset);
    bool undo_changes(Action action);
    bool recover_inactive();
    void suspend_session();
    bool relock();
    bool change(Action action, WriteField field, std::uint64_t value,
                std::optional<std::uint64_t> expected = {});
    bool patch(Action action, profile::Patch patch);
    bool tick(Action action, const Character& current);
    std::optional<LevelStats> read_level_stats(const Character& current) const;
    bool commit_attributes(Action action, const Character& current, std::span<const AttributeEdit> edits,
                           std::optional<LevelStats> expected = {});
    bool restore_position(const Character& current, const Position& value, const Position& original);
    Result position(Action action, const Character& current);
    Result stats(Action action, const Character& current, double value, const AttributeChanges* changes = nullptr);
    Result save_once();
};

Character App::State::character() const {
    Character current{};
    const auto world = process.ptr(at(profile::world_char));
    const auto data = process.ptr(at(profile::game_data));
    current.player = process.ptr(world + 0x80);
    current.attributes = process.ptr(data + 0x10);
    const auto modules = process.ptr(current.player + 0x1f90);
    constexpr unsigned first_module = 0x18, last_module = 0x68;
    using ModulePointers = std::array<std::uintptr_t, (last_module - first_module) / sizeof(std::uintptr_t) + 1>;
    if (const auto pointers = process.read<ModulePointers>(modules + first_module)) {
        const auto module = [&](unsigned offset) {
            return Process::checked_pointer((*pointers)[(offset - first_module) / sizeof(std::uintptr_t)]);
        };
        current.stats = module(0x18);
        current.resist = module(0x20);
        current.behavior = module(0x28);
        current.physics = module(0x68);
        return current;
    }
    current.stats = process.ptr(modules + 0x18);
    current.resist = process.ptr(modules + 0x20);
    current.behavior = process.ptr(modules + 0x28);
    current.physics = process.ptr(modules + 0x68);
    return current;
}

bool App::State::same_loaded_actor(const Character& current) const {
    return current.valid() && character() == current &&
           process.read<int>(current.stats + 0xd8).value_or(0) > 0 && can_write_now();
}

bool App::State::same_ready_actor(const Character& current) const {
    return status.armed && observed == current && same_loaded_actor(current);
}

Ownership App::State::ownership(const WriteOwner& owner) const {
    if (owner.kind == OwnerKind::image) return Ownership::current;
    if (owner.kind == OwnerKind::drop_table || owner.kind == OwnerKind::terrain_table) {
        const auto table = owner.kind == OwnerKind::drop_table ? drop_lot_table(process) : terrain_table(process);
        if (!table) return Ownership::unknown;
        return table == owner.object ? Ownership::current : Ownership::detached;
    }
    const auto current = character();
    if (!current.player || !current.attributes) return Ownership::unknown;
    if (current.player != owner.player || current.attributes != owner.attributes) return Ownership::detached;
    const auto now = owner.kind == OwnerKind::player ? current.player :
                     owner.kind == OwnerKind::attributes ? current.attributes : current.stats;
    if (!now) return Ownership::unknown;
    return now == owner.object ? Ownership::current : Ownership::detached;
}

std::optional<std::uint8_t> App::State::launch_mode() const {
    const auto settings = process.ptr(process.ptr(at(profile::game_data)) + 0x58);
    return process.read<std::uint8_t>(settings + 0x20);
}

std::optional<std::uint8_t> App::State::online_flag() const {
    return process.read<std::uint8_t>(process.ptr(at(profile::game_manager)) + 0xb1c);
}

bool App::State::patch_matches(profile::Patch patch, std::uint64_t expected) const {
    std::uint64_t bytes{};
    return process.read_bytes(at(patch.offset), &bytes, patch.size) && bytes == expected;
}

bool App::State::patches_match() const {
    for (const auto p : {profile::weight, profile::durability})
        if (!patch_matches(p, p.original)) return false;
    const auto keep = profile::souls_keep;
    if (!patch_matches(keep, active[index(Action::souls_keep)] ? keep.modified : keep.original)) return false;
    std::uint64_t getter{};
    return process.read_bytes(at(profile::drop_weight_getter), &getter, 7) &&
           getter == profile::drop_weight_original && process.read<float>(at(profile::animation_transient_default)) == 1.0f;
}

bool App::State::grant_ready() const {
    const auto give = process.read<std::uint64_t>(at(profile::give_item));
    const auto addable = process.read<std::uint64_t>(at(profile::addable_quantity));
    return give == 0x575655182444894cULL && addable == 0x4838ec8348575340ULL &&
           process.ptr(at(profile::map_item));
}

bool App::State::sync_immunity(const Character& current, bool enabled) {
    if (!enabled && !immunity.owned()) {
        immunity_applied = false;
        immunity_uncertain = false;
        return true;
    }
    if (!can_write_now()) return false;
    const bool ok = enabled ? same_ready_actor(current) && immunity.set(process, current.player, all_status_immunities)
                            : immunity.clear(process);
    immunity_uncertain = !ok && immunity.owned();
    if (ok) immunity_applied = enabled;
    return ok;
}

std::optional<Result> App::State::resolve_grant() {
    if (!pending_grant || !offline()) return {};
    auto* gesture_batch = std::get_if<PendingGestureBatch>(&pending_grant->before);
    const bool in_flight = inventory_operation_in_flight(status.pid);
    if (in_flight && !gesture_batch) return {};
    if (collection_batch && collection_batch->entries.front().target.character_generation != character_generation) {
        pending_grant.reset();
        return Result{false, {L"角色已重新载入，最后一项暂无法确认。",
                              L"The character reloaded. The last entry could not be confirmed."}};
    }
    const auto current = character();
    if (!current.valid()) return {};
    const bool first_snapshot = !pending_grant->check_until;
    if (first_snapshot && !in_flight) pending_grant->check_until = GetTickCount64() + 1200;
    if (current != pending_grant->actor) {
        if (in_flight) return {};
        pending_grant.reset();
        return Result{false, LocalizedText{
            L"角色已切换，请回到原角色核对上次操作。",
            L"The active character changed. Check the last operation on the original character."}};
    }
    if (gesture_batch) {
        if (gesture_batch->character_generation != character_generation) {
            if (in_flight) return {};
            pending_grant.reset();
            return Result{false, {L"角色已重新载入，请核对动作批量结果。",
                                  L"The character reloaded. Check the gesture batch results."}};
        }
        const auto records = read_gesture_records(process, current.attributes);
        if (!same_loaded_actor(current)) return {};
        const bool deadline_reached = !in_flight && GetTickCount64() >= pending_grant->check_until;
        if (!records || records->data != gesture_batch->before.data) {
            if (!deadline_reached) return {};
            pending_grant.reset();
            return Result{false, {L"动作记录暂不可读，请在游戏内核对批量结果。",
                                  L"Gesture records could not be read. Check the batch results in-game."}};
        }
        std::size_t unlocked = 0, already = 0;
        std::array<std::uint32_t, gesture_count> learned{};
        for (const auto id : gesture_batch->ids) {
            if (records->unlocked(id) != true) continue;
            if (gesture_batch->before.unlocked(id) == true) ++already;
            else learned[unlocked++] = id;
        }
        gesture_batch->confirmed_unlocked = unlocked;
        const auto requested = gesture_batch->ids.size();
        if (in_flight || (unlocked + already < requested && !deadline_reached)) return {};
        const auto synchronized = unlocked
            ? read_gesture_reward_flags(process, {status.pid, current.player, current.attributes},
                                        std::span<const std::uint32_t>{learned.data(), unlocked})
            : std::optional<bool>{true};
        if (!same_loaded_actor(current)) return {};
        pending_grant.reset();
        return gesture_batch_receipt(requested, unlocked, already, synchronized);
    }
    const PendingGrant pending = *pending_grant;
    if (const auto* sync = std::get_if<PendingGestureSync>(&pending.before)) {
        if (sync->character_generation != character_generation) {
            pending_grant.reset();
            return Result{false, {L"角色已重新载入，请核对动作记录后再同步。",
                                  L"The character reloaded. Review the gesture records before syncing again."}};
        }
        const auto confirmed = read_gesture_flag_sync(process, {status.pid, current.player, current.attributes});
        if (!same_loaded_actor(current)) return {};
        if (confirmed != true && GetTickCount64() < pending.check_until) return {};
        pending_grant.reset();
        return confirmed == true
            ? Result{true, {gesture_sync_confirmed.zh, gesture_sync_confirmed.en}}
            : Result{false, {L"尚未确认动作记录同步，请核对后重试。",
                             L"Could not confirm the gesture sync. Check the records and try again."}};
    }
    if (const auto* id = std::get_if<std::uint32_t>(&pending.before)) {
        const auto unlocked = read_unlocked_gesture(process, current.attributes, *id);
        if (!same_loaded_actor(current)) return {};
        if (unlocked != true && GetTickCount64() < pending.check_until) return {};
        const auto flags_confirmed = unlocked == true
            ? read_gesture_reward_flags(process, {status.pid, current.player, current.attributes},
                                        std::span<const std::uint32_t>{id, 1})
            : std::nullopt;
        if (!same_loaded_actor(current)) return {};
        pending_grant.reset();
        if (unlocked != true)
            return Result{false, {L"未确认动作解锁，请先在游戏内核对动作列表。",
                                  L"Could not confirm the unlock. Check the in-game gesture list."}};
        const auto receipt = flags_confirmed == true ? Phrase{L"已解锁肢体动作。", L"Gesture unlocked."}
                                                     : gesture_flags_unconfirmed;
        return Result{true, {receipt.zh, receipt.en}};
    }
    const auto& before = std::get<InventoryCount>(pending.before);
    const auto after = [&] {
        const item_timing::Scope timing(first_snapshot ? "grant.snapshot.after.first" : "grant.snapshot.after.retry");
        return read_inventory_count(process, current.attributes, before.item_id);
    }();
    if (!offline() || character() != current) return {};
    const bool deadline_reached = GetTickCount64() >= pending.check_until;
    if (!after) {
        if (!deadline_reached) return {};
        pending_grant.reset();
        return Result{false, LocalizedText{
            L"库存暂不可读，未确认本次发放。请先在游戏内核对。",
            L"The inventory could not be read. Check in-game to confirm the grant."}};
    }
    if (!same_inventory_context(before, *after)) {
        pending_grant.reset();
        return Result{false, LocalizedText{
            L"库存对象已更换，无法确认上次发放。请核对背包与库存箱。",
            L"The inventory changed and the last grant could not be confirmed. Check your inventory and storage box."}};
    }
    const auto delta = verify_inventory_delta(before, *after, pending.requested);
    if (!delta && !deadline_reached) return {};
    pending_grant.reset();
    if (!delta) {
        if (after->carried == before.carried && after->stored == before.stored)
            return Result{false, LocalizedText{L"随身背包和库存箱均未读到新增。", L"No increase was detected in your inventory or storage box."}};
        return Result{false, LocalizedText{
            L"库存变动与请求不符。请在游戏内核对。",
            L"The inventory change did not match the request. Check in-game."}};
    }
    const int added = delta->carried + delta->stored;
    const auto count = std::to_wstring(added);
    const auto carried = std::to_wstring(delta->carried);
    const auto stored = std::to_wstring(delta->stored);
    return Result{true, LocalizedText{L"已添加 ×" + count + L"（随身 +" + carried + L"，库存箱 +" + stored + L"）",
                                     L"Added ×" + count + L" (carried +" + carried + L", storage box +" + stored + L")"},
                  static_cast<double>(added)};
}

void App::State::finish_collection_batch() {
    if (!collection_batch || pending_grant) return;
    const auto& batch = *collection_batch;
    const auto confirmed = std::to_wstring(batch.added);
    const auto total = std::to_wstring(batch.entries.size());
    LocalizedText summary{L"已确认 " + confirmed + L" / " + total, L"Confirmed " + confirmed + L" / " + total};
    if (batch.skipped) {
        const auto skipped = std::to_wstring(batch.skipped);
        summary.zh += L" · 已收集 " + skipped;
        summary.en += L" · Already collected " + skipped;
    }
    if (const auto unresolved = batch.next - batch.added - batch.skipped) {
        const auto count = std::to_wstring(unresolved);
        summary.zh += L" · 未确认 " + count;
        summary.en += L" · Unconfirmed " + count;
    }
    if (const auto remaining = batch.entries.size() - batch.next) {
        const auto count = std::to_wstring(remaining);
        summary.zh += L" · 未处理 " + count;
        summary.en += L" · Unprocessed " + count;
    }
    if (!batch.stop_reason.empty()) {
        summary.zh += L"。" + batch.stop_reason.zh;
        summary.en += L". " + batch.stop_reason.en;
    }
    grant_receipt = Result{batch.stop_reason.empty(), std::move(summary)};
    collection_batch.reset();
}

void App::State::accept_grant_result(Result result) {
    if (!collection_batch) {
        grant_receipt = std::move(result);
        return;
    }
    auto& batch = *collection_batch;
    if (!result.ok) batch.stop_reason = std::move(result.message);
    else if (result.amount == 0) ++batch.skipped;
    else ++batch.added;
    if (!batch.stop_reason.empty() || batch.next == batch.entries.size()) finish_collection_batch();
}

void App::State::stop_collection_batch(Phrase reason) {
    if (!collection_batch) return;
    if (collection_batch->stop_reason.empty()) collection_batch->stop_reason = {reason.zh, reason.en};
    finish_collection_batch();
}

void App::State::advance_collection_batch(const Character& current) {
    if (!collection_batch || pending_grant) return;
    auto& batch = *collection_batch;
    if (!batch.stop_reason.empty() || batch.next == batch.entries.size()) {
        finish_collection_batch();
        return;
    }
    const auto& entry = batch.entries[batch.next];
    if (current != batch.actor || entry.target.character_generation != character_generation || !same_ready_actor(current)) {
        stop_collection_batch({L"角色或会话已切换。", L"The character or session changed."});
        return;
    }
    ++batch.next;
    try {
        auto result = grant_one(*entry.item, 1, current, &entry.target);
        if (!pending_grant) accept_grant_result(std::move(result));
        else next_receipt = 0;
    } catch (...) {
        stop_collection_batch({L"当前条目未能确认，请核对游戏进度。", L"The current entry could not be verified. Check your progress in-game."});
    }
}

std::optional<Result> App::State::resolve_sale() {
    if (!pending_sale || inventory_operation_in_flight(status.pid)) return {};
    const auto now = GetTickCount64();
    auto& sale = *pending_sale;
    if (!sale.verify_until) sale.verify_until = now + 1200;
    const auto fail = [&](LocalizedText message) -> std::optional<Result> {
        pending_sale.reset();
        return Result{false, std::move(message)};
    };
    const auto current = character();
    if (current.valid() && current != sale.actor)
        return fail({L"角色已切换，请回到原角色核对本次出售。", L"The character changed. Check the sale on the original character."});
    const auto after = same_loaded_actor(sale.actor) ? read_carried_inventory(process, current.attributes) : std::nullopt;
    if (after && same_loaded_actor(sale.actor)) {
        const auto verified = verify_sold_copies(*after, sale.request.lines, sale.plan, sale.sold);
        if (verified && !verified->quantity && sale.sold == 0)
            return fail({L"未售出物品。请检查装备栏、快捷栏及已记忆的法术。", L"No items sold. Check equipped items, quick slots and attuned spells."});
        if (verified && verified->quantity) {
            const auto count = std::to_wstring(verified->quantity);
            if (after->souls >= static_cast<std::int64_t>(sale.wallet_before) + verified->souls) {
                const auto requested = sale_totals(sale.request.lines).quantity;
                const auto units = verified->quantity == requested ? count : count + L"/" + std::to_wstring(requested);
                const auto total = std::to_wstring(verified->souls);
                pending_sale.reset();
                return Result{true, {L"已出售 " + units + L" 件，获得 " + total + L" 魂。",
                                      L"Sold " + units + L" item(s) for " + total + L" souls."}};
            }
            if (now >= sale.verify_until)
                return fail({L"已核对售出 " + count + L" 件，请在游戏内核对魂数。",
                             L"Verified " + count + L" item(s) sold. Check your soul balance in-game."});
        }
    }
    if (now < sale.verify_until) return {};
    return fail({L"未能确认本次交易，请先在游戏内核对背包和魂数。",
                 L"The sale could not be confirmed. Check inventory and souls in-game before trying again."});
}

bool App::State::change(Action action, WriteField field, std::uint64_t value,
                        std::optional<std::uint64_t> expected) {
    return ownership(field.owner) == Ownership::current && can_write_now() &&
           journal.acquire(process, action, field, value, expected);
}

bool App::State::patch(Action action, profile::Patch patch_data) {
    return change(action, {at(patch_data.offset), {OwnerKind::image}, UINT64_MAX, patch_data.size, true},
                  patch_data.modified, patch_data.original);
}

bool App::State::undo_changes(Action action) {
    if (action == Action::drop_rate) applied_drops.reset();
    if (!journal.contains(action)) return true;
    if (!process.writer() || !can_write_now()) return false;
    return journal.release(process, action, [&](const WriteOwner& owner) {
        const auto state = ownership(owner);
        return can_write_now() ? state : Ownership::unknown;
    });
}

bool App::State::recover_inactive() {
    auto& status_active = active[index(Action::status_immunity)];
    if (immunity_uncertain) status_active = false;
    auto& god_mode_active = active[index(Action::god_mode)];
    if (god_mode_active && std::ranges::any_of(god_mode_components, [&](Action action) { return !active[index(action)]; }))
        god_mode_active = false;
    if (!god_mode_active) {
        for (const auto action : god_mode_components)
            if (!requests[index(action)]) active[index(action)] = false;
    }
    const bool hit_pending = !god_mode_active && hit_protection.owned();
    const bool immunity_pending = immunity_uncertain || status_active != immunity_applied || (!status_active && immunity.owned());
    const bool speed_pending = !active[index(Action::speed)] && action_speed.owned();
    const auto needs_restore = [&](std::size_t i) {
        // Only a fully applied table is eligible for revalidation after loading.
        if (i == index(Action::drop_rate) && status.armed && requests[i] && applied_drops) return false;
        return !active[i] && journal.contains(static_cast<Action>(i));
    };
    if (!hit_pending && !immunity_pending && !speed_pending) {
        if (journal.empty()) return true;
        bool journal_pending = false;
        for (std::size_t i = 0; i < action_count && !journal_pending; ++i)
            journal_pending = needs_restore(i);
        if (!journal_pending) return true;
    }
    if (!process.alive() || !can_write_now()) return false;
    if (!process.writer() && !process.allow_writes()) return false;
    bool recovered = !hit_pending || (can_write_now() && hit_protection.clear());
    if (speed_pending && !action_speed.clear()) recovered = false;
    if (immunity_pending && !sync_immunity(character(), status_active)) {
        status_active = false;
        recovered = false;
    }
    // An action can share a field with another action that is still active.
    for (std::size_t i = 0; i < action_count; ++i) {
        if (needs_restore(i) && !undo_changes(static_cast<Action>(i))) recovered = false;
    }
    if (!status.armed) process.lock();
    return recovered;
}

bool App::State::relock() {
    status.armed = false;
    if (status.pid) maintain_gesture_dispatch(status.pid, true);
    stop_collection_batch({L"修改已关闭。", L"Mods were disabled."});
    action_speed.disarm();
    requests.fill(std::nullopt);
    speed_resume = drops_resume = {};
    active.fill(false);
    next_attempt.fill(0);
    saved.reset();
    undo.reset();
    status.writable = false;
    const bool restored = !process.alive() || recover_inactive();
    process.lock();
    writer_authorized = false;
    grant_available = false;
    gesture_available = false;
    soul_backup_failure.clear();
    return restored;
}

void App::State::suspend_session() {
    if (status.pid) maintain_gesture_dispatch(status.pid, true);
    stop_collection_batch({L"游戏正在切换会话。", L"The game session changed."});
    action_speed.disarm();
    process.lock();
    writer_authorized = false;
    status.writable = false;
    grant_available = false;
    gesture_available = false;
    active.fill(false);
    observed.reset();
    saved.reset();
    undo.reset();
}

bool App::State::apply_drop_rate(const Character& current) {
    if (applied_drops) {
        const item_timing::Scope timing("reload.drops.recheck");
        const auto state = inspect_drop_lots(process, *applied_drops);
        if (state == DropLotState::unavailable || !same_ready_actor(current)) return false;
        if (state == DropLotState::applied) return true;
        if (state == DropLotState::original || state == DropLotState::replaced) {
            // The old fields are already restored or belong to a detached table.
            journal.commit(Action::drop_rate);
            applied_drops.reset();
        } else if (!undo_changes(Action::drop_rate)) {
            return false;
        }
    }
    const item_timing::Scope timing("reload.drops.apply");
    auto lots = find_drop_lots(process);
    if (!lots || lots->empty_weights.empty() || !same_ready_actor(current)) return false;
    for (const auto& weight : lots->empty_weights) {
        if (!change(Action::drop_rate, {weight.address, {OwnerKind::drop_table, lots->table}, UINT16_MAX, 2},
                    0, weight.weight))
            return false;
    }
    if (drop_lot_table(process) != lots->table || !same_ready_actor(current)) return false;
    applied_drops = std::move(lots);
    return true;
}

bool App::State::apply_terrain_immunity(const Character& current) {
    const auto links = find_terrain_links(process);
    if (!links || !same_ready_actor(current)) {
        status.message = {L"地形参数暂不可用或和原版不符，等待重新核对。",
                          L"Terrain parameters are unavailable or do not match the original game. Waiting to recheck."};
        return false;
    }
    const WriteOwner owner{OwnerKind::terrain_table, links->table};
    for (const auto& link : links->hazards) {
        if (!change(Action::terrain_immunity, {link.address, owner, UINT32_MAX, sizeof(std::int32_t)},
                    static_cast<std::uint32_t>(no_contact_effect), static_cast<std::uint32_t>(link.effect)))
            return false;
    }
    if (!same_ready_actor(current) || terrain_table(process) != links->table) return false;
    active_terrain_table = links->table;
    return true;
}

bool App::State::apply_god_mode(const Character& current) {
    if (!hit_protection_verified || !immunity_verified || !HitProtection::verify(process)) return false;
    for (const auto component : god_mode_components) {
        auto& applied = active[index(component)];
        if (!applied) applied = apply(component, current, 0);
        if (!applied) return false;
    }
    // Share the native damage protection with Infinite Health while preserving
    // the game's own death handling and scripted invulnerability settings.
    const WriteOwner owner{OwnerKind::stats, current.stats, current.player, current.attributes};
    if (!same_ready_actor(current) ||
        !change(Action::god_mode, {current.stats + meter_flags_offset, owner, no_damage_mask, 1}, no_damage_mask) ||
        !hit_protection.install(process, current.player))
        return false;
    refill_meter(current, 0xd8);
    return true;
}

void App::State::refill_meter(const Character& current, unsigned offset) {
    const auto now = process.read<int>(current.stats + offset);
    const auto maximum = process.read<int>(current.stats + offset + 4);
    if (now && maximum && *now >= 0 && *now < *maximum && *maximum <= 100000 && same_ready_actor(current))
        process.write(current.stats + offset, *maximum);
}

bool App::State::apply(Action action, const Character& current, double value) {
    if (!same_ready_actor(current)) return false;
    const auto flag = [&](std::uintptr_t address, std::uint8_t mask, OwnerKind kind, std::uintptr_t object) {
        return change(action, {address, {kind, object, current.player, current.attributes}, mask, 1}, mask);
    };
    const auto debug = [&](unsigned offset) {
        return change(action, {at(profile::debug_flags + offset), {OwnerKind::image}, 0xff, 1}, 1);
    };
    const auto stats_flags = current.stats + meter_flags_offset;
    switch (action) {
        case Action::health:
            if (!flag(stats_flags, no_damage_mask, OwnerKind::stats, current.stats) ||
                !flag(stats_flags, 0x04, OwnerKind::stats, current.stats)) return false;
            if (process.read<int>(current.stats + 0xd8).value_or(0) > 0) refill_meter(current, 0xd8);
            return true;
        case Action::focus:
            if (!flag(stats_flags, 0x20, OwnerKind::stats, current.stats)) return false;
            refill_meter(current, 0xe4);
            return true;
        case Action::stamina:
            if (!flag(stats_flags, 0x10, OwnerKind::stats, current.stats)) return false;
            refill_meter(current, 0xf0);
            return true;
        case Action::items_unlimited:
            return flag(current.player + 0x1eea, 0x08, OwnerKind::player, current.player) && debug(4);
        case Action::weight: return patch(action, profile::weight);
        case Action::durability: return patch(action, profile::durability);
        case Action::drop_rate: return apply_drop_rate(current);
        case Action::one_hit: return debug(1);
        case Action::enemy_freeze:
            // The movement switch alone leaves AI and attack animation requests running.
            return debug(profile::debug_no_enemy_attack) && debug(profile::debug_stop_enemy_ai) &&
                   debug(profile::debug_no_enemy_move);
        case Action::status_immunity: return immunity_verified && sync_immunity(current, true);
        case Action::terrain_immunity: return apply_terrain_immunity(current);
        case Action::god_mode: return apply_god_mode(current);
        case Action::souls_keep: return patch(action, profile::souls_keep);
        case Action::speed: {
            const item_timing::Scope timing("reload.speed.apply");
            return speed_verified && action_speed.install(process, current.player, current.behavior, current.physics,
                                                          static_cast<float>(value));
        }
        default: return tick(action, current);
    }
}

bool App::State::tick(Action action, const Character& current) {
    if (!same_ready_actor(current)) return false;
    switch (action) {
        case Action::souls_unlimited: {
            const auto souls = process.read<int>(current.attributes + 0x74);
            if (!souls || *souls < 0 || *souls > soul_cap) return false;
            if (*souls >= infinite_wallet) return true;
            const auto total = process.read<int>(current.attributes + 0x78);
            if (!total || *total < 0) return false;
            const auto raised = std::max(*total, infinite_wallet);
            const std::array edits{AttributeEdit{0x78, *total, raised}, AttributeEdit{0x74, *souls, infinite_wallet}};
            return commit_attributes(action, current, edits);
        }
        default: return false;
    }
}

bool App::State::restore_position(const Character& current, const Position& value, const Position& original) {
    if (!same_ready_actor(current) || !process.write(current.physics + 0x74, value.angle)) return false;
    if (same_ready_actor(current) && process.write(current.physics + 0x80, value.coordinates)) return true;
    if (same_ready_actor(current) && process.read<float>(current.physics + 0x74) == value.angle)
        process.write(current.physics + 0x74, original.angle);
    return false;
}

Result App::State::position(Action action, const Character& current) {
    const auto block_data = process.ptr(process.ptr(current.player + 0x1ac8) + 0x18);
    const auto block = process.read<std::uint32_t>(block_data + 0x4e8);
    const auto coordinates = process.read<std::array<float, 3>>(current.physics + 0x80);
    const auto angle = process.read<float>(current.physics + 0x74);
    if (!block || !coordinates || !angle)
        return {false, LocalizedText{
            L"当前区域坐标不可用。",
            L"Position data for this area is unavailable."}};
    int ceremony = 0;
    if (*block == 0x28000000) {
        const auto field = process.ptr(at(profile::field_area));
        const auto owner = process.ptr(field + 0x10);
        const auto block_index = process.read<int>(field + 0x20);
        const auto count = process.read<int>(owner + 0x18);
        const auto blocks = process.ptr(owner + 0x20);
        if (!block_index || !count || !blocks || *block_index < 0 || *block_index >= *count || *block_index > 4096)
            return {false, LocalizedText{L"当前墓地的地图实例还未加载完成。", L"The current Cemetery of Ash map is still loading."}};
        const auto variant = process.read<int>(blocks + static_cast<unsigned>(*block_index) * 0x70 + 0x64);
        if (!variant) return {false, LocalizedText{L"无法辨别墓地的地图实例。", L"Could not identify the current Cemetery of Ash map."}};
        ceremony = *variant;
    }
    const Position present{*coordinates, *angle, *block, ceremony, current.player, current.attributes};
    if (!usable_position(present))
        return {false, LocalizedText{
            L"请等角色和当前区域加载完成。",
            L"Wait for your character and the current area to finish loading."}};
    if (action == Action::position_save) {
        saved = present;
        return {true, LocalizedText{L"已保存当前位置与朝向。", L"Saved your current position and facing direction."}};
    }

    const auto target = action == Action::position_warp ? saved : undo;
    if (!target)
        return {false, action == Action::position_warp
            ? LocalizedText{L"请先保存位置。", L"Save a position first."}
            : LocalizedText{L"还没有可撤销的传送。", L"There is no teleport to undo."}};
    if (present.block != target->block || present.ceremony != target->ceremony ||
        present.player != target->player || present.attributes != target->attributes)
        return {false, LocalizedText{
            L"传送限于当前角色的同一次地图加载。请重新保存位置。",
            L"Teleporting requires the same character and map instance. Save your position again."}};
    if (!restore_position(current, *target, present)) return {false, LocalizedText{L"写入坐标失败。", L"Could not update your position."}};
    if (action == Action::position_warp) {
        undo = present;
        return {true, LocalizedText{L"已传送到保存的位置。", L"Teleported to the saved position."}};
    }
    undo.reset();
    return {true, LocalizedText{L"已返回传送前的位置。", L"Returned to your position before teleporting."}};
}

Result App::State::save_once() {
    if (backed_up) return {true, {}};
    const Result backup = backup_saves();
    backed_up = backup.ok;
    return backup;
}

std::optional<LevelStats> App::State::read_level_stats(const Character& current) const {
    constexpr unsigned first = 0x44, level_offset = 0x70;
    const auto values = process.read<std::array<int, (level_offset - first) / sizeof(int) + 1>>(current.attributes + first);
    if (!values) return std::nullopt;
    LevelStats stats{};
    for (std::size_t i = 0; i < stat_offsets.size(); ++i) {
        const int value = (*values)[(stat_offsets[i] - first) / sizeof(int)];
        if (value < 1 || value > attribute_max) return std::nullopt;
        stats[i] = value;
    }
    stats.back() = values->back();
    if (stats.back() < 1 || stats.back() > level_max) return std::nullopt;
    return stats;
}

bool App::State::commit_attributes(Action action, const Character& current, std::span<const AttributeEdit> edits,
                                  std::optional<LevelStats> expected) {
    if (journal.contains(action) || !same_ready_actor(current)) return false;
    const WriteOwner owner{OwnerKind::attributes, current.attributes, current.player, current.attributes};
    const auto apply_edits = [&] {
        for (const auto& edit : edits) {
            const WriteField field{current.attributes + edit.offset, owner, UINT32_MAX, 4};
            if (!same_ready_actor(current) || !change(action, field, static_cast<std::uint32_t>(edit.desired),
                                                       static_cast<std::uint32_t>(edit.original))) return false;
        }
        if (!same_ready_actor(current)) return false;
        if (expected && read_level_stats(current) != expected) return false;
        return std::ranges::all_of(edits, [&](const AttributeEdit& edit) {
            return process.read<int>(current.attributes + edit.offset) == edit.desired;
        }) && same_ready_actor(current);
    };
    if (apply_edits()) {
        journal.commit(action);
        return true;
    }
    undo_changes(action);
    return false;
}

Result App::State::stats(Action action, const Character& current, double value, const AttributeChanges* changes) {
    const auto base = current.attributes;
    const auto read = [&](unsigned offset) { return process.read<int>(base + offset); };
    std::vector<AttributeEdit> edits;
    LocalizedText message;
    std::optional<double> amount;
    std::optional<LevelStats> original, expected;

    if (action == Action::souls_add) {
        const auto souls = read(0x74);
        const auto total = read(0x78);
        if (!souls || !total || *souls < 0 || *souls > soul_cap || *total < 0)
            return {false, LocalizedText{L"角色的魂数目前不可用。", L"The character's soul count is unavailable."}};
        const int gained = std::min(static_cast<int>(value), soul_cap - *souls);
        if (!gained) return {false, LocalizedText{L"当前魂数已达到上限。", L"You have reached the soul limit."}, 0};
        const auto next_total = static_cast<int>(std::min<long long>(INT32_MAX, static_cast<long long>(*total) + gained));
        edits = {{0x78, *total, next_total}, {0x74, *souls, *souls + gained}};
        const auto count = std::to_wstring(gained);
        message = LocalizedText{L"已增加 " + count + L" 魂。", L"Added " + count + L" souls."};
        amount = gained;
    } else {
        original = read_level_stats(current);
        if (!original) return {false, LocalizedText{L"当前九项属性或等级数据异常。", L"The current level or attribute data is invalid."}};
        if (changes && (changes->baseline.level != original->back() ||
                        !std::equal(changes->baseline.values.begin(), changes->baseline.values.end(), original->begin())))
            return {false, {L"游戏内的属性已变化。请核对刷新后的数值，再应用修改。",
                            L"The attributes changed in-game. Review the refreshed values before applying your edits."}};
        if (action != Action::reset_level && original->back() != level_from_stats(*original))
            return {false, LocalizedText{
                L"现有等级和九项属性不一致，无法修改属性。",
                L"The current level and attributes are inconsistent, so the attributes could not be updated."}};
        expected = *original;
        if (action == Action::reset_level || changes) {
            const auto job = process.read<std::uint8_t>(base + 0xae);
            if (!job || *job >= starting_stats.size())
                return {false, LocalizedText{
                    L"无法识别角色的起始职业。",
                    L"Could not identify the character's starting class."}};
            const auto& minimums = starting_stats[*job];
            if (changes) {
                for (std::size_t i = 0; i < attribute_count; ++i)
                    if (changes->targets[i]) (*expected)[i] = std::clamp(*changes->targets[i], minimums[i], attribute_max);
            } else {
                std::ranges::copy(minimums, expected->begin());
            }
            expected->back() = level_from_stats(*expected);
            if (expected->back() < 1 || expected->back() > level_max)
                return {false, {L"修改后的等级超出游戏范围。", L"The resulting level is outside the game’s range."}};
            const auto level = std::to_wstring(expected->back());
            message = changes
                ? LocalizedText{L"已应用属性，当前 Lv. " + level + L"。",
                                L"Attributes applied. Current level is " + level + L"."}
                : LocalizedText{L"已恢复起始职业属性和等级（Lv. " + level + L"）。",
                                L"Restored the starting class attributes and level (Lv. " + level + L")."};
        } else {
            const auto stat = attribute_index(action);
            const int gain = std::min({5, attribute_max - (*original)[stat], level_max - original->back()});
            if (!gain)
                return {false, LocalizedText{
                    L"该属性或角色等级已达到上限。",
                    L"This attribute or the character level has reached its limit."}};
            (*expected)[stat] += gain;
            expected->back() += gain;
            const auto count = std::to_wstring(gain);
            const auto level = std::to_wstring(expected->back());
            message = LocalizedText{L"已增加 " + count + L" 点属性，当前 Lv. " + level + L"。",
                                    L"Added " + count + (gain == 1 ? L" attribute point. " : L" attribute points. ") +
                                        L"Current level is " + level + L"."};
        }
        for (std::size_t i = 0; i < stat_offsets.size(); ++i)
            if ((*original)[i] != (*expected)[i]) edits.push_back({stat_offsets[i], (*original)[i], (*expected)[i]});
        if (original->back() != expected->back()) edits.push_back({0x70, original->back(), expected->back()});
    }

    if (!edits.empty()) {
        const auto backup = save_once();
        if (!backup.ok) return backup;
    }
    if (!same_ready_actor(current) || (original && read_level_stats(current) != original))
        return {false, LocalizedText{L"角色或属性在提交前发生了变化。", L"The character or attributes changed before the update."}};
    if (!commit_attributes(action, current, edits, expected))
        return {false, journal.contains(action)
            ? LocalizedText{L"未能确认写入，已保留恢复记录。",
                            L"The update could not be confirmed. Recovery information was retained."}
            : LocalizedText{L"未能确认写入，已回退可归属的改动。",
                            L"The update could not be confirmed. The trainer rolled back the changes it could verify."}};
    return {true, std::move(message), amount};
}

App::App(HINSTANCE instance) : state_(std::make_unique<State>(instance)) {}
App::~App() { state_->relock(); }

void App::poll() {
    auto& s = *state_;
    s.status.confirming_character = false;
    const auto now = GetTickCount64();
    if (!s.process.alive()) {
        if (s.process.base()) {
            s.suspend_session();
            s.process.close();
            s.journal.clear();
            s.immunity.abandon_exited();
            s.hit_protection.abandon_exited();
            s.action_speed.abandon_exited();
            s.immunity_applied = false;
            s.immunity_uncertain = false;
            if (s.pending_grant) {
                const bool gesture_update = std::holds_alternative<PendingGestureSync>(s.pending_grant->before) ||
                                            std::holds_alternative<PendingGestureBatch>(s.pending_grant->before);
                s.pending_grant.reset();
                s.accept_grant_result({false, gesture_update ? LocalizedText{
                    L"游戏已退出。重新载入后请核对动作记录。",
                    L"The game closed. Check your gesture records after reloading."} : LocalizedText{
                    L"游戏已退出，未确认本次发放。请重新载入后核对。",
                    L"The game closed before the grant could be confirmed. Reload your character and check in-game."}});
            }
            if (s.pending_sale) {
                s.pending_sale.reset();
                s.sale_receipt = Result{false, {L"游戏已退出，请重新载入后核对本次出售。",
                                                L"The game closed. Check the sale after reloading."}};
            }
            s.sale_prices = {};
            s.next_sale_check = 0;
            s.soul_backup_failure.clear();
            s.next_attempt.fill(0);
            s.next_recovery = s.next_receipt = s.next_grant_check = 0;
            s.applied_drops.reset();
            s.active_terrain_table = 0;
            s.next_scan = now;
        }
        if (now < s.next_scan) return;
        s.next_scan = now + 1000;
        const bool armed = s.status.armed;
        s.status = {false, false, 0, armed
            ? LocalizedText{L"修改模式已启用，等待游戏启动。", L"Offline mods are enabled. Waiting for the game to start."}
            : LocalizedText{L"离线修改已关闭，等待游戏启动。", L"Offline mods are off. Waiting for the game to start."}, armed};
        s.supported = s.backed_up = s.immunity_verified = s.hit_protection_verified = s.speed_verified = s.sale_verified = false;
        const auto pid = Process::find();
        if (!pid) return;
        s.status = {true, false, pid, LocalizedText{
            L"无法读取游戏进程，请确认游戏与修改器运行在同一权限级别。",
            L"Could not read the game process. Run the game and trainer with the same privileges."}, armed};
        if (!s.process.attach(pid)) {
            s.process.close();
            return;
        }
        s.supported = verify_image(s.process.path()) && s.patches_match();
        s.immunity_verified = s.supported && StatusImmunity::verify(s.process);
        s.hit_protection_verified = s.supported && HitProtection::verify(s.process);
        s.speed_verified = s.supported && ActionSpeed::verify(s.process);
        s.sale_verified = s.supported && verify_inventory_sale(s.process);
    }

    if (!s.supported) {
        s.status.message = LocalizedText{
            L"游戏版本或运行时字节不符。当前支持原版 Steam 1.15.2。",
            L"The game version or runtime does not match. The trainer supports the unmodified Steam 1.15.2 release."};
        return;
    }

    const bool was_writable = s.status.writable;
    s.status.writable = false;
    const auto launch = s.launch_mode();
    const auto online = s.online_flag();
    if ((launch && launch != 1) || (online && online != 0)) {
        s.suspend_session();
        s.status.message = s.journal.empty() && !s.immunity.owned()
            ? LocalizedText{L"已识别 1.15.2，请设为离线启动并从标题画面载入。",
                            L"Version 1.15.2 detected. Set the launch mode to Offline and load a character from the title screen."}
            : LocalizedText{L"联机会话写入已锁定。回到离线角色后将继续恢复原值。",
                            L"Online writes are locked. Restoration will resume after you return to an offline character."};
        return;
    }
    if (!launch || !online) {
        s.suspend_session();
        s.status.message = LocalizedText{L"游戏会话加载中，等待确认离线状态。", L"The game session is loading. Waiting to verify offline mode."};
        return;
    }
    if (s.loading_flags() != 0) {
        s.suspend_session();
        s.set_status_message({L"游戏正在载入，已暂停写入。", L"Game loading. Writes are paused."});
        return;
    }

    maintain_gesture_dispatch(s.status.pid, !s.status.armed);
    const Character current = s.character();
    const bool living = current.valid() && s.process.read<int>(current.stats + 0xd8).value_or(0) > 0;
    const bool ready = living && s.observed == current;
    if (living && !ready) {
        ++s.character_generation;
        s.next_recovery = 0;
        s.next_attempt[index(Action::speed)] = 0;
        s.next_attempt[index(Action::drop_rate)] = 0;
        const auto first_seen = item_timing::now();
        s.speed_resume = s.requests[index(Action::speed)] ? first_seen : item_timing::Time{};
        s.drops_resume = s.requests[index(Action::drop_rate)] ? first_seen : item_timing::Time{};
    }
    s.observed = living ? std::make_optional(current) : std::nullopt;
    if (!ready) {
        s.stop_collection_batch({L"角色离开或重新载入。", L"The character left or reloaded."});
        s.active.fill(false);
        s.saved.reset();
        s.undo.reset();
    }
    if (!ready || !s.writer_authorized) {
        // The death penalty runs after HP can reach zero. Retain only our verified image patch.
        const auto action = Action::souls_keep;
        const auto keep = profile::souls_keep;
        s.active[index(action)] = s.status.armed && s.requests[index(action)] && s.journal.contains(action) &&
                                 s.patch_matches(keep, keep.modified);
    }
    if (s.active[index(Action::drop_rate)] &&
        (!s.applied_drops || drop_lot_table(s.process) != s.applied_drops->table))
        s.active[index(Action::drop_rate)] = false;
    if (s.active[index(Action::terrain_immunity)] && terrain_table(s.process) != s.active_terrain_table)
        s.active[index(Action::terrain_immunity)] = false;

    if (now < s.next_recovery || !s.recover_inactive()) {
        if (now >= s.next_recovery) s.next_recovery = now + 250;
        s.status.message = LocalizedText{L"等待可核对的游戏对象以恢复原值。", L"Waiting to verify the game state before restoring original values."};
        return;
    }
    if (!ready) {
        s.status.confirming_character = living && s.status.armed;
        s.status.message = s.status.armed
            ? LocalizedText{L"角色加载中，已保留开关选择。", L"Your character is loading. Selected settings are queued."}
            : LocalizedText{L"离线修改已关闭，等待角色载入。", L"Offline mods are off. Waiting for a character."};
        return;
    }
    if (s.pending_grant && now >= s.next_receipt) {
        s.next_receipt = now + 250;
        if (auto result = s.resolve_grant()) s.accept_grant_result(std::move(*result));
    }
    if (s.pending_sale && now >= s.next_sale_check) {
        s.next_sale_check = now + 250;
        if (auto result = s.resolve_sale()) s.sale_receipt = std::move(result);
    }
    if (!s.status.armed) {
        s.set_status_message({L"离线角色已就绪，修改已关闭。", L"Offline character ready. Mods are off."});
        return;
    }
    if (!s.can_write_now()) return;
    if (!s.writer_authorized || !s.process.writer()) {
        if (!s.patches_match()) {
            s.process.lock();
            s.writer_authorized = false;
            s.status.message = LocalizedText{
                L"检测到游戏代码被其他工具改动。请重启游戏后再连接。",
                L"Another tool appears to have modified the game code. Restart the game and reconnect."};
            return;
        }
        if (!s.process.writer() && !s.process.allow_writes()) {
            s.status.message = LocalizedText{
                L"无法取得已确认离线会话的写入权限。",
                L"Could not obtain write access for the verified offline session."};
            return;
        }
        s.writer_authorized = true;
    }

    s.status.writable = true;
    if (s.pending_sale)
        s.set_status_message({L"等待游戏确认出售和魂数。", L"Waiting for the game to confirm the sale and soul balance."});
    else if (s.pending_grant && std::holds_alternative<PendingGestureSync>(s.pending_grant->before))
        s.set_status_message({L"等待游戏确认动作记录同步。", L"Waiting for the game to confirm the gesture sync."});
    else if (s.pending_grant && std::holds_alternative<PendingGestureBatch>(s.pending_grant->before))
        s.set_status_message({L"游戏正在逐项解锁动作。", L"The game is unlocking gestures one at a time."});
    else if (s.pending_grant)
        s.set_status_message(std::holds_alternative<std::uint32_t>(s.pending_grant->before)
            ? Phrase{L"等待游戏确认动作解锁。", L"Waiting for the game to confirm the gesture unlock."}
            : Phrase{L"等待上次发放结束并回读库存。", L"Waiting for the previous grant to finish and the inventory to be verified."});
    else
        s.set_status_message({L"Steam 1.15.2 · 离线修改已启用。", L"Steam 1.15.2 · Offline mods active."});
    if (!s.catalog.empty() && (!was_writable || now >= s.next_grant_check)) {
        s.grant_available = s.grant_ready();
        s.gesture_available = verify_gesture_reward(s.process) &&
                              read_unlocked_gesture(s.process, current.attributes, 1).has_value();
        s.next_grant_check = now + 500;
    }
    bool publish_timing = false;
    for (const auto i : apply_order) {
        if (!s.requests[i] || now < s.next_attempt[i]) continue;
        const auto action = static_cast<Action>(i);
        if (action == Action::souls_unlimited && s.pending_sale) continue;
        if (action == Action::souls_unlimited && !s.backed_up) {
            const auto backup = s.save_once();
            if (!backup.ok) {
                s.soul_backup_failure = backup.message;
                s.next_attempt[i] = now + 1000;
                continue;
            }
            s.soul_backup_failure.clear();
        }
        if (!s.active[i]) {
            s.active[i] = s.apply(action, current, *s.requests[i]);
            if (s.active[i] && (action == Action::speed || action == Action::drop_rate)) {
                const bool speed = action == Action::speed;
                auto& start = speed ? s.speed_resume : s.drops_resume;
                item_timing::mark(speed ? "reload.speed.ready" : "reload.drops.ready", std::exchange(start, {}));
                publish_timing = true;
            }
        } else if (action == Action::souls_unlimited)
            s.active[i] = s.tick(action, current);
        if (s.active[i]) continue;
        const bool reload_sensitive = action == Action::speed || action == Action::drop_rate;
        s.next_attempt[i] = now + (reload_sensitive ? 60 : 300);
        if (action == Action::drop_rate && s.applied_drops) continue;
        if (s.undo_changes(action) && s.recover_inactive()) continue;
        s.status.writable = false;
        s.status.message = LocalizedText{
            L"写入未完成，保留恢复记录并暂停后续操作。",
            L"The update did not complete. Recovery information was retained and further operations are paused."};
        return;
    }
    if (publish_timing) item_timing::flush();
    if (!s.pending_grant && s.requests[index(Action::souls_unlimited)] && !s.backed_up &&
        !s.soul_backup_failure.empty())
        s.status.message = s.soul_backup_failure;
    s.advance_collection_batch(current);
}

const Status& App::status() const { return state_->status; }
const std::vector<Item>& App::items() const { return state_->catalog; }
bool App::requested(Action action) const { return index(action) < action_count && state_->requests[index(action)].has_value(); }
bool App::enabled(Action action) const { return requested(action) && state_->active[index(action)]; }

bool App::available(Action action) const {
    const auto& s = *state_;
    if (index(action) >= action_count || action == Action::edit_attributes) return false;
    if (requested(action)) return true;
    if (action == Action::god_mode) return !s.status.writable || (s.hit_protection_verified && s.immunity_verified);
    if (action == Action::speed) return !s.status.writable || s.speed_verified;
    if (continuous_action(action)) return !s.status.writable || action != Action::status_immunity || s.immunity_verified;
    if (!s.status.writable) return false;
    if (action == Action::souls_add && s.pending_sale) return false;
    if (action == Action::position_warp) return s.saved.has_value();
    if (action == Action::position_undo) return s.undo.has_value();
    return true;
}

Result Status::not_ready() const {
    if (!armed) return {false, {L"请先点击「启用离线修改」。", L"Click Enable Offline Mods first."}};
    if (!writable && !message.empty()) return {false, message};
    return {false, {L"请等待离线角色就绪。", L"Wait for your offline character to be ready."}};
}

Result App::set_mods_enabled(bool enabled) {
    auto& s = *state_;
    if (enabled == s.status.armed) return {true, s.status.message};
    if (!enabled) {
        if (!s.relock()) {
            s.status.message = LocalizedText{
                L"已暂停修改。恢复记录仍在，等离线角色重新就绪后继续恢复。",
                L"Mods are paused. Restoration will resume when an offline character is ready."};
            return {false, s.status.message};
        }
        s.status.message = LocalizedText{L"离线修改已关闭。", L"Offline mods are off."};
        return {true, LocalizedText{L"离线修改已关闭，临时改动已恢复。", L"Offline mods are off. Temporary changes have been restored."}};
    }
    s.status.armed = true;
    s.status.message = s.status.found
        ? LocalizedText{L"修改模式已启用，等待离线角色就绪。", L"Offline mods are enabled. Waiting for an offline character."}
        : LocalizedText{L"修改模式已启用，等待游戏启动。", L"Offline mods are enabled. Waiting for the game to start."};
    return {true, s.status.message};
}

bool App::update_requested_speed(double value) {
    auto& s = *state_;
    constexpr auto i = index(Action::speed);
    if (!s.requests[i] || !std::isfinite(value)) return false;
    value = std::clamp(value, 0.1, 10.0);
    if (*s.requests[i] == value) return false;
    // The next worker poll restores the old setting before applying the new one.
    s.requests[i] = value;
    s.active[i] = false;
    s.next_attempt[i] = 0;
    return true;
}

Result App::invoke(Action action, double value) {
    auto& s = *state_;
    if (!available(action)) return {false, LocalizedText{L"当前操作尚未就绪。", L"This action is not available yet."}};
    const auto i = index(action);
    const bool covered_by_god_mode = s.active[index(Action::god_mode)] &&
                                     std::ranges::find(god_mode_components, action) != god_mode_components.end();
    if (s.requests[i]) {
        s.requests[i].reset();
        if (action == Action::speed) s.speed_resume = {};
        if (action == Action::drop_rate) s.drops_resume = {};
        s.next_attempt[i] = 0;
        if (covered_by_god_mode)
            return {true, {L"已关闭单独开关。无敌模式仍提供这项保护。",
                           L"Standalone switch off. God Mode still provides this protection."}};
        s.active[i] = false;
        if (action == Action::speed) s.action_speed.disarm();
        if (action == Action::souls_unlimited) s.soul_backup_failure.clear();
        if (!s.undo_changes(action) || !s.recover_inactive())
            return {false, LocalizedText{
                L"已取消开关选择，等待恢复原值。",
                L"The setting was turned off. Waiting to restore original values."}};
        return {true, LocalizedText{L"已关闭。", L"Turned off."}};
    }
    if (continuous_action(action)) {
        if (action == Action::speed) {
            if (!std::isfinite(value))
                return {false, LocalizedText{
                    L"请输入角色动作倍率。",
                    L"Enter a character animation speed multiplier."}};
            value = std::clamp(value, 0.1, 10.0);
        }
        s.requests[i] = value;
        s.next_attempt[i] = 0;
        if (covered_by_god_mode)
            return {true, {L"已单独启用。关闭无敌模式后仍会生效。",
                           L"Enabled independently. It will stay active when God Mode is turned off."}};
        const auto message = !s.status.armed
            ? LocalizedText{L"已预选。点击「启用离线修改」后等待应用。", L"Preset selected. Click Enable Offline Mods to apply it when ready."}
            : s.status.writable
                ? LocalizedText{L"已选择，等待应用。", L"Selected. Waiting to apply."}
                : LocalizedText{L"已预选，离线角色就绪后自动应用。", L"Preset selected. It will apply when your offline character is ready."};
        return {true, message, action == Action::speed ? std::make_optional(value) : std::nullopt};
    }

    poll();
    if (!available(action)) return {false, LocalizedText{L"当前操作尚未就绪。", L"This action is not available yet."}};
    const auto current = s.character();
    if (!s.same_ready_actor(current)) return {false, LocalizedText{L"请载入离线角色。", L"Load an offline character to continue."}};
    if (action >= Action::position_save && action <= Action::position_undo) return s.position(action, current);
    if (action == Action::souls_add) {
        if (!std::isfinite(value) || std::floor(value) != value)
            return {false, LocalizedText{
                L"请输入整数魂数。",
                L"Enter a whole number of souls."}};
        value = std::clamp(value, 1.0, static_cast<double>(soul_cap));
    }
    return s.stats(action, current, value);
}

std::optional<AttributeSnapshot> App::read_attributes() const {
    const auto& s = *state_;
    if (!s.supported || !s.observed || !s.same_loaded_actor(*s.observed)) return std::nullopt;
    const auto values = s.read_level_stats(*s.observed);
    if (!values || !s.same_loaded_actor(*s.observed)) return std::nullopt;
    AttributeSnapshot snapshot{.character_generation = s.character_generation, .level = values->back()};
    std::copy_n(values->begin(), attribute_count, snapshot.values.begin());
    return snapshot;
}

std::optional<CollectionProgress> App::read_collections() const {
    const auto& s = *state_;
    if (!s.supported || !s.process.alive()) return std::nullopt;
    const auto current = s.character();
    if (!current.valid() || s.process.read<int>(current.stats + 0xd8).value_or(0) <= 0) return std::nullopt;
    auto progress = read_collection_progress(s.process, current.attributes);
    if (s.character() != current || s.process.read<int>(current.stats + 0xd8).value_or(0) <= 0)
        return std::nullopt;
    if (progress && s.observed == current) progress->character_generation = s.character_generation;
    return progress;
}

std::optional<InventoryView> App::read_inventory() {
    auto& s = *state_;
    if (!s.supported || !s.process.alive()) return std::nullopt;
    const auto current = s.character();
    if (!current.valid() || s.process.read<int>(current.stats + 0xd8).value_or(0) <= 0) return std::nullopt;
    const auto inventory = read_carried_inventory(s.process, current.attributes);
    if (!inventory) return std::nullopt;
    s.sale_prices.refresh(s.process);
    auto rows = group_inventory(*inventory, s.sale_prices);
    if (s.character() != current || s.process.read<int>(current.stats + 0xd8).value_or(0) <= 0) return std::nullopt;
    return InventoryView{{s.status.pid, current.player, current.attributes}, std::move(rows)};
}

Result App::edit_attributes(const AttributeChanges& changes) {
    poll();
    auto& s = *state_;
    const auto current = s.character();
    if (!s.status.writable || !s.same_ready_actor(current)) return s.status.not_ready();
    if (s.observed != current || changes.baseline.character_generation != s.character_generation)
        return {false, {L"已切换角色或重新载入，请核对当前属性后再编辑。",
                        L"The character changed or reloaded. Review the current attributes before editing."}};
    return s.stats(Action::edit_attributes, current, 0, &changes);
}

Result App::prepare_close() {
    const auto pid = state_->status.pid;
    const bool gesture_idle = !pid || maintain_gesture_dispatch(pid, true);
    const bool in_flight = pid && inventory_operation_in_flight(pid);
    if (state_->pending_sale && in_flight)
        return {false, {L"本次出售仍在执行，完成后再关闭。", L"The sale is still running. Wait for it to finish before closing."}};
    if (in_flight || !gesture_idle)
        return {false, {L"上一项添加或同步仍在执行，完成后再关闭。",
                        L"The last addition or sync is still running. Wait for it to finish before closing."}};
    if (state_->relock()) return {true, {}};
    return {false, LocalizedText{
        L"仍有原值等待恢复。请载入离线角色，或退出游戏后再关闭修改器。",
        L"Restoration is still pending. Load an offline character or close the game before closing the trainer."}};
}

bool App::can_grant() const {
    const auto& s = *state_;
    return s.status.writable && !s.grant_busy() && !s.pending_sale && s.grant_available;
}

bool App::can_grant_gesture() const {
    const auto& s = *state_;
    return s.status.writable && !s.grant_busy() && !s.pending_sale && s.gesture_available;
}

bool App::grant_pending() const {
    return state_->grant_busy();
}

std::optional<Result> App::take_grant_receipt() {
    return std::exchange(state_->grant_receipt, std::nullopt);
}

Result App::grant(const Item& item, int quantity) {
    auto& s = *state_;
    poll();
    if (!s.status.writable || s.grant_busy() || s.pending_sale || !s.offline())
        return {false, LocalizedText{L"离线物品功能当前不可用。", L"Offline item grants are currently unavailable."}};
    const auto found = std::ranges::find(s.catalog, item.id, &Item::id);
    if (found == s.catalog.end()) return {false, LocalizedText{L"请选择目录中的物品。", L"Select an item from the catalogue."}};
    return s.grant_one(*found, quantity, s.character());
}

Result App::grant_collection(std::vector<CollectionGrant> selections) {
    auto& s = *state_;
    poll();
    if (selections.empty() || selections.size() > CollectionEntries{}.size())
        return {false, {L"请选择要添加的收集缺项。", L"Select missing collection entries first."}};
    const auto first = selections.front();
    if (!s.status.writable) return s.status.not_ready();
    if (!(first.group == Collection::gestures ? can_grant_gesture() : can_grant()))
        return {false, {L"暂时无法发放，请稍后重试。", L"Grants are unavailable. Try again shortly."}};
    const auto current = s.character();
    if (first.character_generation != s.character_generation || !s.same_ready_actor(current))
        return {false, {L"角色已切换，请重新选择收集缺项。", L"The character changed. Select the missing entries again."}};

    PendingCollectionBatch batch{.actor = current, .entries = {}, .stop_reason = {}};
    batch.entries.reserve(selections.size());
    CollectionEntries seen;
    for (const auto& selection : selections) {
        const auto id = collection_grant_id(selection.group, selection.entry);
        if (!id || selection.group != first.group || selection.character_generation != first.character_generation)
            return {false, {L"收集选择已变化，请重新选择。", L"The collection selection changed. Select the entries again."}};
        if (seen.test(selection.entry)) continue;
        const auto item = std::ranges::find(s.catalog, *id, &Item::id);
        if (item == s.catalog.end())
            return {false, {L"所选条目在当前物品目录中不可用。", L"A selected entry is unavailable in the item catalogue."}};
        seen.set(selection.entry);
        batch.entries.push_back({selection, &*item});
    }
    if (first.group == Collection::gestures) {
        const auto before = read_gesture_records(s.process, current.attributes);
        if (!before || !s.same_ready_actor(current))
            return {false, {L"暂时无法核对当前角色的动作记录。",
                            L"Could not verify the active character's gesture records."}};
        PendingGestureBatch pending{first.character_generation, *before, {}};
        pending.ids.reserve(batch.entries.size());
        for (const auto& entry : batch.entries) {
            const auto id = entry.item->id & 0xffffu;
            if (!before->unlocked(id).has_value())
                return {false, {L"选中的动作记录无法核对，请刷新后重试。",
                                L"A selected gesture record could not be verified. Refresh and try again."}};
            pending.ids.push_back(id);
        }
        const auto backup = s.save_once();
        if (!backup.ok) return backup;
        if (!s.same_ready_actor(current))
            return {false, {L"角色或会话已切换，未提交解锁。",
                            L"The character or session changed before the unlock was sent."}};

        const auto result = unlock_gestures(s.process, {s.status.pid, current.player, current.attributes}, pending.ids);
        switch (result.result) {
            case GestureUnlockResult::unlocked:
            case GestureUnlockResult::already_unlocked:
            case GestureUnlockResult::flag_pending:
                return gesture_batch_receipt(pending.ids.size(), result.unlocked, result.already, result.flags_pending == 0);
            case GestureUnlockResult::pending:
                s.pending_grant = PendingGrant{current, std::move(pending)};
                s.next_receipt = 0;
                return {false, {L"已提交动作批量解锁，正在等待游戏确认…",
                                L"Gesture batch submitted. Waiting for game confirmation…"}};
            case GestureUnlockResult::busy:
                return {false, {gesture_operation_busy.zh, gesture_operation_busy.en}};
            case GestureUnlockResult::invalid:
            case GestureUnlockResult::failed:
                break;
        }
        return {false, {L"未能提交动作批量解锁，请核对当前角色后重试。",
                        L"Could not start the gesture batch. Check the active character and try again."}};
    }
    s.collection_batch = std::move(batch);
    return {true, {L"已提交选择，正在逐项核对…", L"Selection submitted. Checking each entry…"}};
}

Result App::sync_gesture_records(std::uint64_t character_generation) {
    auto& s = *state_;
    poll();
    if (!s.status.writable) return s.status.not_ready();
    if (!can_grant_gesture())
        return {false, {L"暂时无法同步动作，请稍后重试。", L"Gesture sync is unavailable. Try again shortly."}};
    const auto current = s.character();
    if (character_generation != s.character_generation || !s.same_ready_actor(current))
        return {false, {L"角色已切换，请重新核对动作进度。",
                        L"The character changed. Review the gesture progress again."}};
    const auto records = read_gesture_records(s.process, current.attributes);
    const auto gestures = collections[collection_index(Collection::gestures)].entries;
    if (!records || !std::ranges::all_of(gestures, [&](const auto& entry) { return records->unlocked(entry.id) == true; }))
        return {false, {L"需确认当前角色已集齐 33 个动作才能同步。",
                        L"All 33 gestures must be verified on the current character before syncing."}};

    const auto backup = s.save_once();
    if (!backup.ok) return backup;
    if (!s.same_ready_actor(current))
        return {false, {L"角色或会话已切换，未提交同步。",
                        L"The character or session changed before the sync was sent."}};
    switch (sync_completed_gesture_flags(s.process, {s.status.pid, current.player, current.attributes})) {
        case GestureUnlockResult::unlocked:
            return {true, {gesture_sync_confirmed.zh, gesture_sync_confirmed.en}};
        case GestureUnlockResult::already_unlocked:
            return {true, {L"游戏已处理此成就。请在 Steam 核对成就状态。",
                           L"The game already processed this achievement. Check its status in Steam."}};
        case GestureUnlockResult::pending:
            s.pending_grant = PendingGrant{current, PendingGestureSync{character_generation}};
            s.next_receipt = 0;
            return {false, {L"已提交同步，正在等待游戏确认…", L"Sync submitted. Waiting for game confirmation…"}};
        case GestureUnlockResult::busy:
            return {false, {gesture_operation_busy.zh, gesture_operation_busy.en}};
        case GestureUnlockResult::invalid:
        case GestureUnlockResult::failed:
        case GestureUnlockResult::flag_pending:
            break;
    }
    return {false, {L"未能同步动作记录，请核对角色进度后重试。",
                    L"Could not sync the gesture records. Check your character's progress and try again."}};
}

std::optional<LocalizedText> App::collection_grant_progress() const {
    if (state_->pending_grant) {
        if (const auto* gestures = std::get_if<PendingGestureBatch>(&state_->pending_grant->before)) {
            const auto count = std::to_wstring(gestures->confirmed_unlocked);
            const auto total = std::to_wstring(gestures->ids.size());
            return LocalizedText{L"已解锁 " + count + L" / " + total + L" · 正在继续…",
                                 L"Unlocked " + count + L" / " + total + L" · In progress…"};
        }
    }
    if (!state_->collection_batch) return {};
    const auto& batch = *state_->collection_batch;
    const auto count = std::to_wstring(batch.added + batch.skipped);
    const auto total = std::to_wstring(batch.entries.size());
    if (!batch.stop_reason.empty())
        return LocalizedText{L"已核对 " + count + L" / " + total + L"，等待当前操作回执。",
                             L"Checked " + count + L" / " + total + L". Waiting for the active receipt."};
    return LocalizedText{L"正在逐项核对 · " + count + L" / " + total,
                         L"Checking entries · " + count + L" / " + total};
}

Result App::State::grant_one(const Item& item, int quantity, const Character& current, const CollectionGrant* collection) {
    const bool gesture = is_gesture_catalog_id(item.id);
    if (gesture ? !gesture_available : !grant_ready())
        return {false, {L"暂时无法核对该操作的游戏数据。", L"The game data for this operation could not be verified."}};
    quantity = !collection && item_accepts_quantity(item.id) ? std::clamp(quantity, 1, 999) : 1;
    const auto backup = [&] {
        const item_timing::Scope timing(backed_up ? "grant.backup.reused" : "grant.backup.first");
        return save_once();
    }();
    if (!backup.ok) return backup;
    if (!same_ready_actor(current)) return {false, LocalizedText{L"离线角色已经切换。", L"The active offline character changed."}};
    if (collection && collection->group == Collection::infusions) {
        const auto progress = read_collection_progress(process, current.attributes);
        if (!progress || !progress->obtained[collection_index(collection->group)] || !same_ready_actor(current))
            return {false, {L"暂时无法核对收集进度，请刷新后重试。", L"Collection progress is unavailable. Refresh and try again."}};
        if ((*progress->obtained[collection_index(collection->group)])[collection->entry])
            return {true, {L"当前角色已完成该收集项。", L"The character already completed this collection entry."}, 0};
    }
    if (gesture) {
        const auto native_record_id = item.id & 0xffffu;
        switch (unlock_gesture(process, {status.pid, current.player, current.attributes}, native_record_id)) {
            case GestureUnlockResult::unlocked:
                return {true, {L"已解锁肢体动作。", L"Gesture unlocked."}};
            case GestureUnlockResult::flag_pending:
                return {true, {gesture_flags_unconfirmed.zh, gesture_flags_unconfirmed.en}};
            case GestureUnlockResult::already_unlocked:
                return {true, {L"当前角色已经学会这个动作。", L"This character already knows the gesture."},
                        collection ? std::optional<double>(0) : std::nullopt};
            case GestureUnlockResult::pending:
                pending_grant = PendingGrant{current, native_record_id, 1};
                next_receipt = 0;
                return {false, {L"动作解锁已提交，正在等待游戏确认…", L"Unlock submitted. Waiting for game confirmation…"}};
            case GestureUnlockResult::busy:
                return {false, {gesture_operation_busy.zh, gesture_operation_busy.en}};
            case GestureUnlockResult::invalid:
                return {false, {L"暂时无法核对当前角色的动作数据。", L"Could not verify the active character's gesture data."}};
            case GestureUnlockResult::failed:
                return {false, {L"游戏未能解锁这个动作。", L"The game could not unlock this gesture."}};
        }
    }
    const auto before = [&] {
        const item_timing::Scope timing("grant.snapshot.before");
        return read_inventory_count(process, current.attributes, item.id);
    }();
    if (!before || !same_ready_actor(current))
        return {false, LocalizedText{
            L"当前角色的背包或库存箱尚未能稳定读取。",
            L"The character's inventory or storage box is still loading."}};
    if (collection && collection->group < Collection::gestures && (before->carried > 0 || before->stored > 0))
        return {true, {L"当前角色已持有该收集物品。", L"The character already has this collection item."}, 0};

    bool may_have_changed = false;
    const auto submission = grant_inventory(process.writer(), at(profile::map_item), at(profile::give_item),
                                            at(profile::addable_quantity), {process.base(), current.player, current.attributes},
                                            item.id, quantity, may_have_changed);
    if (!may_have_changed) return submission;
    const int submitted = submission.amount ? std::min(quantity, static_cast<int>(*submission.amount)) : quantity;
    pending_grant = PendingGrant{current, *before, submitted};
    next_receipt = 0;
    if (auto result = resolve_grant()) return *result;
    return {false, LocalizedText{
        L"请求已发出，完成后将核对背包与库存箱。",
        L"Request sent. The trainer will verify your inventory and storage box when it finishes."}};
}

bool App::can_sell_inventory() const {
    const auto& s = *state_;
    return s.status.writable && s.sale_verified && !s.grant_busy() && !s.pending_sale;
}

bool App::sale_pending() const {
    return state_->pending_sale.has_value();
}

std::optional<Result> App::take_sale_receipt() {
    return std::exchange(state_->sale_receipt, std::nullopt);
}

Result App::sell_inventory(SaleRequest request) {
    auto& s = *state_;
    if (!s.status.writable) return s.status.not_ready();
    if (!can_sell_inventory() || inventory_operation_in_flight(s.status.pid))
        return {false, {L"暂时无法出售，请稍后重试。", L"Selling is unavailable. Try again shortly."}};
    const auto current = s.character();
    if (request.owner != InventoryOwner{s.status.pid, current.player, current.attributes} ||
        !s.same_ready_actor(current))
        return {false, {L"当前角色已切换，请重新选择物品。", L"The active character changed. Select the items again."}};

    const auto backup = s.save_once();
    if (!backup.ok) return backup;
    const auto before = read_carried_inventory(s.process, current.attributes);
    if (!before || !s.same_ready_actor(current))
        return {false, {L"背包暂不可读，请稍后重试。", L"The inventory is temporarily unavailable. Try again shortly."}};
    auto plan = plan_inventory_sale(*before, request.lines);
    if (!plan)
        return {false, {L"物品数量或装备状态已变化，请刷新后重新选择。",
                        L"The quantity or equipped slots changed. Refresh and select again."}};
    s.sale_prices.refresh(s.process);
    for (const auto& [item, quantity] : request.lines) {
        const auto terms = s.sale_prices.lookup(item.id);
        if (terms.price != item.price || terms.rarity != item.rarity || terms.shield != item.shield)
            return {false, {L"物品资料已变化，请刷新后重新选择。",
                            L"Item data changed. Refresh and select again."}};
    }
    const auto total = sale_totals(request.lines).souls;
    if (total > inventory_soul_limit - before->souls)
        return {false, {L"魂数将超过游戏上限，请减少出售数量。",
                        L"This sale would exceed the soul limit. Reduce the quantity."}};
    const auto native = execute_inventory_sale(s.process, request.owner, *plan, total);
    if (!native.launched)
        return {false, {L"游戏未能启动出售，请稍后重试。", L"The game could not start the sale. Try again shortly."}};
    s.next_sale_check = 0;
    s.pending_sale = PendingSale{current, std::move(request), std::move(*plan), before->souls, native.sold};
    if (auto receipt = s.resolve_sale()) return *receipt;
    return {true, {L"出售已提交，正在核对背包和魂数。", L"Sale submitted. Verifying inventory and soul balance."}};
}

int App::run_probe() const {
    const auto& s = *state_;
    const auto current = s.character();
    const auto launch = s.launch_mode();
    const auto online = s.online_flag();
    const auto loading = s.loading_flags();
    const auto drops = s.supported ? find_drop_lots(s.process) : std::nullopt;
    const auto counts = current.valid() ? read_inventory_count(s.process, current.attributes, 0x400001f4) : std::nullopt;
    const auto stats = current.valid() ? s.read_level_stats(current) : std::nullopt;
    std::printf("pid=%lu\nimage_and_patches=%s\ncharacter_loaded=%s\nlaunch_mode=%d\nengine_online=%d\noffline=%s\nitem_anchors=%s\ninventory_layout=%s\nlevel_consistency=%s\nstatus_immunity_entry=%s\ncatalog_rows=%zu\ndrop_slots=%zu\nwrite_handle=%s\n",
                s.status.pid, s.supported ? "verified" : "unverified", current.valid() ? "yes" : "no",
                launch ? static_cast<int>(*launch) : -1, online ? static_cast<int>(*online) : -1,
                launch == 1 && online == 0 ? "yes" : "no", s.grant_ready() ? "verified" : "unverified",
                counts ? "verified" : "unverified", stats && level_from_stats(*stats) == stats->back() ? "verified" : "unverified",
                s.immunity_verified ? "verified" : "unverified", s.catalog.size(),
                drops ? drops->empty_weights.size() : 0, s.process.writer() ? "present" : "absent");
    if (loading) std::printf("loading_flags=0x%08x\n", *loading);
    else std::printf("loading_flags=unavailable\n");
    std::printf("hit_protection_entry=%s\n", s.hit_protection_verified ? "verified" : "unverified");
    std::printf("action_speed_entry=%s\n", s.speed_verified ? "verified" : "unverified");
    std::printf("gesture_unlock_entry=%s\n", s.supported && verify_gesture_reward(s.process) ? "verified" : "unverified");
    std::printf("inventory_sale_entry=%s\n", s.sale_verified ? "verified" : "unverified");
    const auto progress = read_collections();
    for (std::size_t group = 0; group < collections.size(); ++group) {
        const auto& collection = collections[group];
        std::printf("collection_%s=", collection.key);
        if (progress && progress->obtained[group])
            std::printf("%zu/%zu\n", progress->obtained[group]->count(), collection.entries.size());
        else std::printf("unavailable/%zu\n", collection.entries.size());
    }
    return s.supported && !s.catalog.empty() ? 0 : 1;
}

}
