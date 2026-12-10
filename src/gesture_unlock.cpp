#include "gesture_unlock.hpp"

#include "inventory_sale.hpp"
#include "process.hpp"
#include "profile.hpp"

#include <algorithm>

namespace ds3 {
namespace {

// GestureGameData's permanent unlock routine takes the third field of its
// gesture metadata row, a different ID from the serialized record's ID.
constexpr std::array<std::uint32_t, gesture_count> native_ids{
    27, 24, 25, 33, 22, 46, 28, 50, 48, 35, 36, 38, 34, 23, 37, 32, 30,
    41, 26, 52, 53, 40, 31, 56, 39, 47, 49, 29, 55, 54, 44, 45, 51,
};
// The EMEVD reward shows a named Goods entry. These IDs are only used for
// the original popup, never inserted into inventory.
constexpr std::array<std::uint32_t, gesture_count> popup_ids{
    9001, 9008, 9009, 9006, 9000, 9025, 9015, 9029, 9027, 9004, 9016,
    9018, 9002, 9007, 9017, 9003, 9013, 9021, 9005, 9031, 9032, 9020,
    9014, 9035, 9019, 9026, 9028, 9012, 9034, 9033, 9023, 9024, 9030,
};
// Original common event 6099 waits on these 26 flags. The seven gestures
// already learned by a new character have no acquisition flag.
constexpr std::array<std::uint32_t, gesture_count> acquisition_flags{
     0,    0,    0,    0, 6050, 6074, 6056, 6078, 6076,    0,    0,
    6066, 6062, 6051, 6065,    0, 6058, 6069, 6054, 6080, 6081, 6068,
    6059, 6084, 6067, 6075, 6077, 6057, 6083, 6082, 6072, 6073, 6079,
};
constexpr std::array<std::uint8_t, 16> unlock_entry{
    0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x6c, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x57,
};
constexpr std::array<std::uint8_t, 9> set_unlocked_bit{0x41, 0x83, 0x4c, 0x86, 0x10, 0x01, 0xb0, 0x01, 0xeb};
constexpr std::uintptr_t popup_slot = 0x475fdd8;
constexpr std::uintptr_t popup_function = 0x7047d0;
constexpr std::array<std::uint8_t, 16> popup_entry{
    0x40, 0x53, 0x48, 0x83, 0xec, 0x40, 0x48, 0x8b, 0x41, 0x10, 0x33, 0xdb, 0x44, 0x8b, 0xda, 0x44,
};
constexpr std::uintptr_t flags_slot = 0x4752f68;
constexpr std::uintptr_t flag_read = 0x4c5350;
constexpr std::uintptr_t flag_write = 0x4c5e20;
constexpr std::array<std::uint8_t, 16> flag_read_entry{
    0x40, 0x53, 0x48, 0x83, 0xec, 0x20, 0x80, 0xb9, 0x28, 0x02, 0, 0, 0, 0x8b, 0xda, 0x74,
};
constexpr std::array<std::uint8_t, 16> flag_write_entry{
    0x40, 0x55, 0x57, 0x41, 0x54, 0x41, 0x57, 0x48, 0x83, 0xec, 0x58, 0x80, 0xb9, 0x28, 0x02, 0,
};
constexpr std::uintptr_t player_data_vtable = 0x27c5918;
constexpr unsigned gesture_data_offset = 0x7b8;
constexpr unsigned gesture_records_offset = 0x10;

std::uintptr_t event_flags(const Process& process) {
    const auto manager = process.ptr(process.base() + flags_slot);
    return manager && process.read<std::uint8_t>(manager + 0x228).value_or(0) ? manager : 0;
}

bool all_learned(const GestureRecords& records) {
    for (std::uint32_t id = 1; id <= gesture_count; ++id)
        if (records.unlocked(id) != true) return false;
    return true;
}

} // namespace

std::optional<bool> GestureRecords::unlocked(std::uint32_t id) const {
    if (!id || id > packed.size()) return std::nullopt;
    const auto record = packed[id - 1];
    // The native routine treats a high-word sentinel as an invalid slot.
    if (((record >> 1) & 0x7fffu) != id || (record >> 16) == 0xffffu) return std::nullopt;
    return (record & 1u) != 0;
}

std::optional<GestureRecords> read_gesture_records(const Process& process, std::uintptr_t attributes) {
    if (!Process::checked_pointer(attributes) || process.ptr(attributes) != process.base() + player_data_vtable)
        return std::nullopt;
    const auto manager_slot = process.base() + profile::game_data;
    const auto manager = process.ptr(manager_slot);
    if (!manager || process.ptr(manager + 0x10) != attributes) return std::nullopt;
    const auto slot = attributes + gesture_data_offset;
    const auto data = process.ptr(slot);
    if (!data || process.ptr(data) != process.base() + gesture_data_vtable) return std::nullopt;

    // The game serializes 41 packed words, with the unlock flag in bit zero.
    const auto records = process.read<decltype(GestureRecords::packed)>(data + gesture_records_offset);
    if (!records || process.read<decltype(GestureRecords::packed)>(data + gesture_records_offset) != records ||
        process.ptr(slot) != data || process.ptr(manager + 0x10) != attributes || process.ptr(manager_slot) != manager)
        return std::nullopt;
    return GestureRecords{data, *records};
}

std::optional<bool> read_unlocked_gesture(const Process& process, std::uintptr_t attributes, std::uint32_t id) {
    const auto records = read_gesture_records(process, attributes);
    return records ? records->unlocked(id) : std::nullopt;
}

std::optional<std::uint32_t> read_native_gesture_id(const Process& process, std::uint32_t id) {
    if (!id || id > native_ids.size()) return std::nullopt;
    const auto native_id = process.read<std::uint32_t>(process.base() + gesture_native_map + id * 16u + 8u);
    return native_id == native_ids[id - 1] ? native_id : std::nullopt;
}

bool verify_gesture_unlock(const Process& process) {
    return process.alive() &&
           process.read<std::array<std::uint8_t, unlock_entry.size()>>(process.base() + gesture_unlock_function) == unlock_entry &&
           process.read<std::array<std::uint8_t, set_unlocked_bit.size()>>(process.base() + 0x59f30d) == set_unlocked_bit;
}

bool verify_gesture_reward(const Process& process) {
    const auto base = process.base();
    return verify_gesture_unlock(process) &&
           process.read<std::array<std::uint8_t, popup_entry.size()>>(base + popup_function) == popup_entry &&
           process.read<std::array<std::uint8_t, flag_read_entry.size()>>(base + flag_read) == flag_read_entry &&
           process.read<std::array<std::uint8_t, flag_write_entry.size()>>(base + flag_write) == flag_write_entry;
}

std::optional<GestureReward> read_gesture_reward(const Process& process, std::uint32_t id) {
    const auto native = read_native_gesture_id(process, id);
    if (!native) return std::nullopt;
    return GestureReward{id, *native, popup_ids[id - 1], acquisition_flags[id - 1]};
}

std::optional<GestureRequest> make_gesture_request(const Process& process, const InventoryOwner& owner,
                                                  const GestureRecords& records, std::uint32_t id) {
    if (!verify_gesture_reward(process) || id > gesture_count || (!id && !all_learned(records))) return std::nullopt;
    const auto base = process.base();
    const auto flags = event_flags(process);
    const auto popup = id ? process.ptr(base + popup_slot) : 0;
    const auto native_id = id ? read_native_gesture_id(process, id) : std::optional<std::uint32_t>{0u};
    if (!flags || !native_id) return std::nullopt;
    return GestureRequest{
        base + profile::world_char, base + profile::game_data, base + profile::game_manager,
        base + profile::loading_flags, owner.player, owner.attributes, records.data,
        base + gesture_data_vtable, base + gesture_unlock_function, base + gesture_native_map, id, *native_id,
        base + popup_slot, popup, base + popup_function, base + flags_slot, flags, base + flag_read,
        base + flag_write, id ? popup_ids[id - 1] : 0, id ? acquisition_flags[id - 1] : 0, acquisition_flags, 0,
    };
}

namespace {

struct GestureEventSnapshot {
    GestureRecords records;
    std::array<std::uint32_t, 4> words;

    bool set(std::uint32_t id) const {
        const auto index = id % 1000;
        return (words[index / 32] & (0x80000000u >> (index % 32))) != 0;
    }
};

std::optional<GestureEventSnapshot> read_gesture_event_snapshot(const Process& process, const InventoryOwner& owner) {
    if (!process.alive() || process.ptr(process.ptr(process.base() + profile::world_char) + 0x80) != owner.player)
        return std::nullopt;
    const auto records = read_gesture_records(process, owner.attributes);
    if (!records) return std::nullopt;
    const auto manager = event_flags(process);
    if (!manager) return std::nullopt;
    const auto table_slot = process.ptr(manager + 0x218);
    const auto table = process.ptr(table_slot);
    const auto group = table ? process.ptr(table + 0x60) : 0;
    if (!group) return std::nullopt;
    using FlagWords = std::array<std::uint32_t, 4>;
    const auto words = process.read<FlagWords>(group);
    if (!words || process.read<FlagWords>(group) != words || process.ptr(table + 0x60) != group ||
        process.ptr(table_slot) != table || process.ptr(manager + 0x218) != table_slot || event_flags(process) != manager ||
        process.ptr(process.ptr(process.base() + profile::game_data) + 0x10) != owner.attributes ||
        process.ptr(owner.attributes + gesture_data_offset) != records->data ||
        process.ptr(process.ptr(process.base() + profile::world_char) + 0x80) != owner.player)
        return std::nullopt;
    return GestureEventSnapshot{*records, *words};
}

} // namespace

std::optional<bool> read_gesture_flag_sync(const Process& process, const InventoryOwner& owner) {
    const auto snapshot = read_gesture_event_snapshot(process, owner);
    if (!snapshot || !all_learned(snapshot->records)) return std::nullopt;
    return snapshot->set(gesture_achievement_event) || std::ranges::all_of(acquisition_flags, [&](auto id) {
        return !id || snapshot->set(id);
    });
}

std::optional<bool> read_gesture_reward_flags(const Process& process, const InventoryOwner& owner,
                                              std::span<const std::uint32_t> ids) {
    if (ids.empty()) return true;
    const auto snapshot = read_gesture_event_snapshot(process, owner);
    if (!snapshot) return std::nullopt;
    bool confirmed = true;
    for (const auto id : ids) {
        if (!id || id > gesture_count || snapshot->records.unlocked(id) != true) return std::nullopt;
        const auto flag = acquisition_flags[id - 1];
        if (flag && !snapshot->set(flag)) confirmed = false;
    }
    return confirmed;
}

} // namespace ds3
