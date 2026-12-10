#include "collection_progress.hpp"

#include "gesture_unlock.hpp"
#include "item_grant.hpp"
#include "process.hpp"
#include "profile.hpp"

#include <algorithm>

namespace ds3 {
namespace {

#include "collection_catalog.inc"

// File version and image hash are checked before this reader runs.
constexpr std::uintptr_t player_data_vtable = 0x27c5918;
constexpr std::uintptr_t trophy_data_vtable = 0x27c7dd0;
constexpr unsigned character_data_offset = 0x10;
constexpr unsigned trophy_data_offset = 0x08;
constexpr unsigned infusion_flags_offset = 0x1c;

std::optional<CollectionEntries> read_gestures(const Process& process, std::uintptr_t attributes) {
    const auto records = read_gesture_records(process, attributes);
    if (!records) return std::nullopt;

    CollectionEntries obtained;
    for (std::size_t i = 0; i < std::size(gestures); ++i) {
        const auto unlocked = records->unlocked(gestures[i].id);
        if (!unlocked) return std::nullopt;
        obtained[i] = *unlocked;
    }
    return obtained;
}

std::optional<CollectionEntries> read_infusions(const Process& process, std::uintptr_t manager) {
    const auto slot = manager + trophy_data_offset;
    const auto data = process.ptr(slot);
    if (!data || process.ptr(data) != process.base() + trophy_data_vtable) return std::nullopt;

    // The game's smithing achievement tests bits 1 through 15 here.
    const auto flags = process.read<std::uint32_t>(data + infusion_flags_offset);
    if (!flags || process.read<std::uint32_t>(data + infusion_flags_offset) != flags ||
        process.ptr(slot) != data) return std::nullopt;
    CollectionEntries obtained;
    for (std::size_t i = 0; i < std::size(infusions); ++i)
        obtained[i] = (*flags & (1u << infusions[i].id)) != 0;
    return obtained;
}

} // namespace

constinit const std::array<CollectionDefinition, collection_count> collections{{
    {"rings", {L"所有的戒指", L"Master of Rings"}, rings},
    {"sorceries", {L"所有的魔法", L"Master of Sorceries"}, sorceries},
    {"pyromancies", {L"所有的咒术", L"Master of Pyromancies"}, pyromancies},
    {"miracles", {L"所有的奇迹", L"Master of Miracles"}, miracles},
    {"gestures", {L"所有的肢体动作", L"Master of Expression"}, gestures},
    {"infusions", {L"所有的质变强化", L"Master of Infusion"}, infusions},
}};

std::optional<CollectionProgress> read_collection_progress(const Process& process, std::uintptr_t attributes) {
    const auto manager_slot = process.base() + profile::game_data;
    const auto manager = process.ptr(manager_slot);
    if (!manager || process.ptr(manager + character_data_offset) != attributes ||
        process.ptr(attributes) != process.base() + player_data_vtable)
        return std::nullopt;

    CollectionProgress progress;
    if (const auto items = read_collection_inventory(process, attributes)) {
        for (std::size_t group = 0; group < collection_index(Collection::gestures); ++group) {
            auto& obtained = progress.obtained[group].emplace();
            const auto entries = collections[group].entries;
            for (std::size_t i = 0; i < entries.size(); ++i)
                obtained[i] = std::ranges::binary_search(*items, entries[i].id);
        }
    }
    progress.obtained[collection_index(Collection::gestures)] = read_gestures(process, attributes);
    progress.obtained[collection_index(Collection::infusions)] = read_infusions(process, manager);
    if (process.ptr(manager_slot) != manager || process.ptr(manager + character_data_offset) != attributes)
        return std::nullopt;
    return progress;
}

} // namespace ds3
