#include "app.hpp"
#include "drop_lots.hpp"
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
#include <bit>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <initializer_list>
#include <numeric>
#include <shlobj.h>
#include <span>
#include <string_view>

namespace ds3 {
namespace {

constexpr std::size_t action_count = static_cast<std::size_t>(Action::count);
constexpr std::size_t index(Action action) { return static_cast<std::size_t>(action); }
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

struct PendingGrant {
    Character actor;
    InventoryCount before;
    int requested{};
    ULONGLONG check_until{};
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

struct App::State {
    explicit State(HINSTANCE instance) : catalog(load_items(instance)) {}

    Process process;
    Status status;
    std::vector<Item> catalog;
    bool supported{}, backed_up{}, immunity_verified{}, immunity_uncertain{}, hit_protection_verified{};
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
    bool immunity_applied{};
    std::uintptr_t active_drop_table{};
    std::uintptr_t active_terrain_table{};
    std::optional<Position> saved, undo;
    std::optional<PendingGrant> pending_grant;
    bool grant_available{};
    ULONGLONG next_grant_check{};
    ULONGLONG next_receipt{};
    std::optional<Result> grant_receipt;

    std::uintptr_t at(std::uintptr_t offset) const { return process.base() + offset; }
    void set_status_message(Phrase message) {
        if (status.message.zh != message.zh) status.message.zh.assign(message.zh);
        if (status.message.en != message.en) status.message.en.assign(message.en);
    }
    Character character() const;
    std::optional<std::uint8_t> launch_mode() const;
    std::optional<std::uint8_t> online_flag() const;
    bool offline() const { return launch_mode() == 1 && online_flag() == 0; }
    bool same_loaded_actor(const Character& current) const;
    bool same_ready_actor(const Character& current) const;
    Ownership ownership(const WriteOwner& owner) const;
    bool patch_matches(profile::Patch patch, std::uint64_t expected) const;
    bool patches_match() const;
    bool grant_ready() const;
    std::optional<Result> resolve_grant();
    bool sync_immunity(const Character& current, bool enabled);
    bool apply(Action action, const Character& current, double value);
    bool apply_drop_rate();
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
    if (!current.valid() || !offline() || character() != current) return false;
    return process.read<int>(current.stats + 0xd8).value_or(0) > 0;
}

bool App::State::same_ready_actor(const Character& current) const {
    return status.armed && same_loaded_actor(current);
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
                     owner.kind == OwnerKind::attributes ? current.attributes :
                     owner.kind == OwnerKind::behavior ? current.behavior : current.stats;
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
    if (!offline()) return false;
    const bool ok = enabled ? same_ready_actor(current) && immunity.set(process, current.player, all_status_immunities)
                            : immunity.clear(process);
    immunity_uncertain = !ok && immunity.owned();
    if (ok) immunity_applied = enabled;
    return ok;
}

std::optional<Result> App::State::resolve_grant() {
    if (!pending_grant || grant_in_flight(status.pid) || !offline()) return {};
    const auto current = character();
    if (!current.valid()) return {};
    const bool first_snapshot = !pending_grant->check_until;
    if (first_snapshot) pending_grant->check_until = GetTickCount64() + 1200;
    const PendingGrant pending = *pending_grant;
    if (current != pending.actor) {
        pending_grant.reset();
        return Result{false, LocalizedText{
            L"角色已切换。上次发放请在原角色的背包及库存箱核对。",
            L"The active character changed. Check the previous character's inventory and storage box for the last grant."}};
    }
    const auto after = [&] {
        const item_timing::Scope timing(first_snapshot ? "grant.snapshot.after.first" : "grant.snapshot.after.retry");
        return read_inventory_count(process, current.attributes, pending.before.item_id);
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
    if (!same_inventory_context(pending.before, *after)) {
        pending_grant.reset();
        return Result{false, LocalizedText{
            L"库存对象已更换，无法确认上次发放。请核对背包与库存箱。",
            L"The inventory changed and the last grant could not be confirmed. Check your inventory and storage box."}};
    }
    const auto delta = verify_inventory_delta(pending.before, *after, pending.requested);
    if (!delta && !deadline_reached) return {};
    pending_grant.reset();
    if (!delta) {
        if (after->carried == pending.before.carried && after->stored == pending.before.stored)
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

bool App::State::change(Action action, WriteField field, std::uint64_t value,
                        std::optional<std::uint64_t> expected) {
    return offline() && ownership(field.owner) == Ownership::current &&
           journal.acquire(process, action, field, value, expected);
}

bool App::State::patch(Action action, profile::Patch patch_data) {
    return change(action, {at(patch_data.offset), {OwnerKind::image}, UINT64_MAX, patch_data.size, true},
                  patch_data.modified, patch_data.original);
}

bool App::State::undo_changes(Action action) {
    if (!journal.contains(action)) return true;
    if (!process.writer() || !offline()) return false;
    return journal.release(process, action, [&](const WriteOwner& owner) {
        return offline() ? ownership(owner) : Ownership::unknown;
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
    if (!hit_pending && !immunity_pending) {
        if (journal.empty()) return true;
        bool journal_pending = false;
        for (std::size_t i = 0; i < action_count && !journal_pending; ++i)
            journal_pending = !active[i] && journal.contains(static_cast<Action>(i));
        if (!journal_pending) return true;
    }
    if (!process.alive() || !offline()) return false;
    if (!process.writer() && !process.allow_writes()) return false;
    bool recovered = !hit_pending || hit_protection.clear();
    if (immunity_pending && !sync_immunity(character(), status_active)) {
        status_active = false;
        recovered = false;
    }
    // An action can share a field with another action that is still active.
    for (std::size_t i = 0; i < action_count; ++i) {
        if (!active[i] && !undo_changes(static_cast<Action>(i))) recovered = false;
    }
    if (!status.armed) process.lock();
    return recovered;
}

bool App::State::relock() {
    status.armed = false;
    requests.fill(std::nullopt);
    active.fill(false);
    next_attempt.fill(0);
    saved.reset();
    undo.reset();
    status.writable = false;
    const bool restored = !process.alive() || recover_inactive();
    process.lock();
    writer_authorized = false;
    grant_available = false;
    soul_backup_failure.clear();
    return restored;
}

void App::State::suspend_session() {
    process.lock();
    writer_authorized = false;
    status.writable = false;
    grant_available = false;
    active.fill(false);
    observed.reset();
    saved.reset();
    undo.reset();
}

bool App::State::apply_drop_rate() {
    const auto lots = find_drop_lots(process);
    if (!lots || lots->empty_weights.empty()) return false;
    for (const auto& weight : lots->empty_weights) {
        if (!change(Action::drop_rate, {weight.address, {OwnerKind::drop_table, lots->table}, UINT16_MAX, 2},
                    0, weight.weight))
            return false;
    }
    active_drop_table = lots->table;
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
        case Action::drop_rate: return apply_drop_rate();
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
            if (!current.behavior || process.read<std::uint64_t>(at(profile::animation_rate_read)) != profile::animation_rate_instruction)
                return false;
            const auto address = current.behavior + profile::animation_rate_offset;
            const auto baseline = process.read<float>(address);
            if (!baseline || !std::isfinite(*baseline) || *baseline <= 0 || *baseline > 100) return false;
            const WriteOwner owner{OwnerKind::behavior, current.behavior, current.player, current.attributes};
            return change(action, {address, owner, UINT32_MAX, 4}, std::bit_cast<std::uint32_t>(static_cast<float>(value)),
                          std::bit_cast<std::uint32_t>(*baseline));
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
    const auto now = GetTickCount64();
    if (!s.process.alive()) {
        if (s.process.base()) {
            s.suspend_session();
            s.process.close();
            s.journal.clear();
            s.immunity.abandon_exited();
            s.hit_protection.abandon_exited();
            s.immunity_applied = false;
            s.immunity_uncertain = false;
            if (s.pending_grant) {
                s.pending_grant.reset();
                s.grant_receipt = Result{false, LocalizedText{
                    L"游戏已退出，未确认本次发放。请重新载入后核对。",
                    L"The game closed before the grant could be confirmed. Reload your character and check in-game."}};
            }
            s.soul_backup_failure.clear();
            s.next_attempt.fill(0);
            s.next_recovery = s.next_receipt = s.next_grant_check = 0;
            s.active_drop_table = 0;
            s.active_terrain_table = 0;
            s.next_scan = now;
        }
        if (now < s.next_scan) return;
        s.next_scan = now + 1000;
        const bool armed = s.status.armed;
        s.status = {false, false, 0, armed
            ? LocalizedText{L"修改模式已启用，等待游戏启动。", L"Offline mods are enabled. Waiting for the game to start."}
            : LocalizedText{L"等待 DARK SOULS III 运行", L"Waiting for DARK SOULS III"}, armed};
        s.supported = s.backed_up = s.immunity_verified = s.hit_protection_verified = false;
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

    const Character current = s.character();
    const bool living = current.valid() && s.process.read<int>(current.stats + 0xd8).value_or(0) > 0;
    const bool ready = living && s.observed == current;
    if (living && !ready) ++s.character_generation;
    s.observed = living ? std::make_optional(current) : std::nullopt;
    if (!ready) {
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
    if (s.active[index(Action::drop_rate)] && drop_lot_table(s.process) != s.active_drop_table)
        s.active[index(Action::drop_rate)] = false;
    if (s.active[index(Action::terrain_immunity)] && terrain_table(s.process) != s.active_terrain_table)
        s.active[index(Action::terrain_immunity)] = false;

    if (now < s.next_recovery || !s.recover_inactive()) {
        if (now >= s.next_recovery) s.next_recovery = now + 250;
        s.status.message = LocalizedText{L"等待可核对的游戏对象以恢复原值。", L"Waiting to verify the game state before restoring original values."};
        return;
    }
    if (!ready) {
        s.status.message = s.status.armed
            ? LocalizedText{L"角色加载中，已保留开关选择。", L"Your character is loading. Selected settings are queued."}
            : LocalizedText{L"已识别 1.15.2，请载入角色。", L"Version 1.15.2 detected. Load a character to continue."};
        return;
    }
    if (s.pending_grant && now >= s.next_receipt) {
        s.next_receipt = now + 250;
        if (auto result = s.resolve_grant()) s.grant_receipt = std::move(result);
    }
    if (!s.status.armed) {
        s.set_status_message({L"Steam 1.15.2 · 离线角色已就绪。", L"Steam 1.15.2 · Offline character ready."});
        return;
    }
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
    if (s.pending_grant)
        s.set_status_message({L"等待上次发放结束并回读库存。", L"Waiting for the previous grant to finish and the inventory to be verified."});
    else
        s.set_status_message({L"Steam 1.15.2 · 离线修改已启用。", L"Steam 1.15.2 · Offline mods active."});
    if (!s.catalog.empty() && (!was_writable || now >= s.next_grant_check)) {
        s.grant_available = s.grant_ready();
        s.next_grant_check = now + 500;
    }
    for (std::size_t i = 0; i < action_count; ++i) {
        if (!s.requests[i] || now < s.next_attempt[i]) continue;
        const auto action = static_cast<Action>(i);
        if (action == Action::souls_unlimited && !s.backed_up) {
            const auto backup = s.save_once();
            if (!backup.ok) {
                s.soul_backup_failure = backup.message;
                s.next_attempt[i] = now + 1000;
                continue;
            }
            s.soul_backup_failure.clear();
        }
        if (!s.active[i]) s.active[i] = s.apply(action, current, *s.requests[i]);
        else if (action == Action::souls_unlimited)
            s.active[i] = s.tick(action, current);
        if (s.active[i]) continue;
        s.next_attempt[i] = now + 300;
        if (s.undo_changes(action) && s.recover_inactive()) continue;
        s.status.writable = false;
        s.status.message = LocalizedText{
            L"写入未完成，保留恢复记录并暂停后续操作。",
            L"The update did not complete. Recovery information was retained and further operations are paused."};
        return;
    }
    if (!s.pending_grant && s.requests[index(Action::souls_unlimited)] && !s.backed_up &&
        !s.soul_backup_failure.empty())
        s.status.message = s.soul_backup_failure;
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
    if (continuous_action(action)) return !s.status.writable || action != Action::status_immunity || s.immunity_verified;
    if (!s.status.writable) return false;
    if (action == Action::position_warp) return s.saved.has_value();
    if (action == Action::position_undo) return s.undo.has_value();
    return true;
}

Result App::unlock() {
    auto& s = *state_;
    if (s.status.armed) {
        if (!s.relock()) {
            s.status.message = LocalizedText{
                L"已暂停修改。恢复记录仍在，等离线角色重新就绪后继续恢复。",
                L"Mods are paused. Restoration will resume when an offline character is ready."};
            return {false, s.status.message};
        }
        s.status.message = LocalizedText{L"已退出修改模式。", L"Offline mod mode is off."};
        return {true, LocalizedText{L"已关闭临时改动并退出修改模式。", L"Temporary changes were cleared and offline mod mode is off."}};
    }
    s.status.armed = true;
    s.status.message = s.status.found
        ? LocalizedText{L"修改模式已启用，等待离线角色就绪。", L"Offline mods are enabled. Waiting for an offline character."}
        : LocalizedText{L"修改模式已启用，等待游戏启动。", L"Offline mods are enabled. Waiting for the game to start."};
    return {true, s.status.message};
}

Result App::invoke(Action action, double value) {
    auto& s = *state_;
    if (!available(action)) return {false, LocalizedText{L"当前操作尚未就绪。", L"This action is not available yet."}};
    const auto i = index(action);
    const bool covered_by_god_mode = s.active[index(Action::god_mode)] &&
                                     std::ranges::find(god_mode_components, action) != god_mode_components.end();
    if (s.requests[i]) {
        s.requests[i].reset();
        s.next_attempt[i] = 0;
        if (covered_by_god_mode)
            return {true, {L"已关闭单独开关。无敌模式仍提供这项保护。",
                           L"Standalone switch off. God Mode still provides this protection."}};
        s.active[i] = false;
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
    return progress;
}

Result App::edit_attributes(const AttributeChanges& changes) {
    poll();
    auto& s = *state_;
    const auto current = s.character();
    if (!s.status.writable || !s.same_ready_actor(current))
        return {false, {L"请先启用离线修改并载入角色，再应用属性。",
                        L"Enable Offline Mods and load a character before applying attributes."}};
    if (s.observed != current || changes.baseline.character_generation != s.character_generation)
        return {false, {L"已切换角色或重新载入，请核对当前属性后再编辑。",
                        L"The character changed or reloaded. Review the current attributes before editing."}};
    return s.stats(Action::edit_attributes, current, 0, &changes);
}

Result App::prepare_close() {
    if (state_->pending_grant && grant_in_flight(state_->status.pid))
        return {false, LocalizedText{
            L"上一项物品发放仍在执行，完成后再关闭。",
            L"The last item grant is still running. Wait for it to finish before closing."}};
    if (state_->relock()) return {true, {}};
    return {false, LocalizedText{
        L"仍有原值等待恢复。请载入离线角色，或退出游戏后再关闭修改器。",
        L"Restoration is still pending. Load an offline character or close the game before closing the trainer."}};
}

bool App::can_grant() const {
    const auto& s = *state_;
    return s.status.writable && !s.pending_grant && s.grant_available;
}

bool App::grant_pending() const {
    return state_->pending_grant.has_value();
}

std::optional<Result> App::take_grant_receipt() {
    return std::exchange(state_->grant_receipt, std::nullopt);
}

Result App::grant(const Item& item, int quantity) {
    auto& s = *state_;
    poll();
    if (!s.status.writable || s.pending_grant || s.catalog.empty() || !s.offline() || !s.grant_ready())
        return {false, LocalizedText{L"离线物品功能当前不可用。", L"Offline item grants are currently unavailable."}};
    const auto found = std::ranges::find(s.catalog, item.id, &Item::id);
    if (found == s.catalog.end()) return {false, LocalizedText{L"请选择目录中的物品。", L"Select an item from the catalogue."}};
    quantity = item_accepts_quantity(found->id) ? std::clamp(quantity, 1, 999) : 1;
    const auto current = s.character();
    const auto backup = [&] {
        const item_timing::Scope timing(s.backed_up ? "grant.backup.reused" : "grant.backup.first");
        return s.save_once();
    }();
    if (!backup.ok) return backup;
    if (!s.same_ready_actor(current)) return {false, LocalizedText{L"离线角色已经切换。", L"The active offline character changed."}};
    const auto before = [&] {
        const item_timing::Scope timing("grant.snapshot.before");
        return read_inventory_count(s.process, current.attributes, found->id);
    }();
    if (!before || !s.same_ready_actor(current))
        return {false, LocalizedText{
            L"当前角色的背包或库存箱尚未能稳定读取。",
            L"The character's inventory or storage box is still loading."}};

    bool may_have_changed = false;
    const auto submission = grant_inventory(s.process.writer(), s.at(profile::map_item), s.at(profile::give_item),
                                            s.at(profile::addable_quantity),
                                            {s.process.base(), current.player, current.attributes},
                                            found->id, quantity, may_have_changed);
    if (!may_have_changed) return submission;
    const int submitted = submission.amount ? std::min(quantity, static_cast<int>(*submission.amount)) : quantity;
    s.pending_grant = PendingGrant{current, *before, submitted};
    if (auto result = s.resolve_grant()) return *result;
    return {false, LocalizedText{
        L"请求已发出，完成后将核对背包与库存箱。",
        L"Request sent. The trainer will verify your inventory and storage box when it finishes."}};
}

int App::run_probe() const {
    const auto& s = *state_;
    const auto current = s.character();
    const auto launch = s.launch_mode();
    const auto online = s.online_flag();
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
    std::printf("hit_protection_entry=%s\n", s.hit_protection_verified ? "verified" : "unverified");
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
