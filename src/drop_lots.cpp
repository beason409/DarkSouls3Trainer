#include "drop_lots.hpp"
#include "game_params.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <memory>
#include <utility>

namespace ds3 {
namespace {

constexpr unsigned slot_count = 8;

struct ItemLotRow {
    std::array<std::int32_t, slot_count> items;
    std::array<std::uint32_t, slot_count> categories;
    std::array<std::uint16_t, slot_count> weights;
    std::array<std::int16_t, slot_count> cumulative_weights;
    std::array<std::int32_t, slot_count> slot_flags;
    std::int32_t acquisition_flag;
    std::int32_t cumulative_flag;
    std::uint8_t cumulative_limit;
    std::uint8_t rarity;
    std::array<std::uint8_t, slot_count> quantities;
    std::uint8_t luck_flags;
    std::uint8_t cumulative_reset_flags;
    std::int8_t clear_count;
    std::array<std::uint8_t, 3> reserved;
};
static_assert(sizeof(ItemLotRow) == 0x98 && offsetof(ItemLotRow, weights) == 0x40 &&
              offsetof(ItemLotRow, quantities) == 0x8a);

constexpr ParamLayout item_lot{19, 2790, 0x105d0, sizeof(ItemLotRow), 0, 703400040};
// Indexes 0–3 are weapons, armor, rings and goods in the repository.
constexpr std::array<ParamLayout, 4> equipment{{
    {0, 2515, 60424, 608, 1000, 90060000},
    {1, 593, 14296, 400, 1, 99003000},
    {2, 133, 3256, 96, 10000, 910000},
    {3, 418, 10096, 128, 60, 3780000},
}};
constexpr std::array<std::uint32_t, equipment.size()> item_categories{
    0x00000000, 0x10000000, 0x20000000, 0x40000000,
};

using EquipmentHeaders = std::array<std::vector<ParamRowHeader>, equipment.size()>;

bool valid_item(const EquipmentHeaders& equipment_rows, std::int32_t id, std::uint32_t category) {
    if (id <= 0) return false;
    const auto match = std::ranges::find(item_categories, category);
    if (match == item_categories.end()) return false;
    const auto& rows = equipment_rows[static_cast<std::size_t>(match - item_categories.begin())];
    return std::ranges::binary_search(rows, id, {}, &ParamRowHeader::id);
}

}

std::uintptr_t drop_lot_table(const Process& process) {
    return param_table(process, item_lot.index);
}

std::optional<DropLots> find_drop_lots(const Process& process) {
    const auto table = drop_lot_table(process);
    if (!read_param_rows(process, table, item_lot)) return std::nullopt;

    EquipmentHeaders equipment_rows;
    for (std::size_t i = 0; i < equipment.size(); ++i) {
        const auto& layout = equipment[i];
        auto rows = read_param_rows(process, param_table(process, layout.index), layout);
        if (!rows) return std::nullopt;
        equipment_rows[i] = std::move(*rows);
    }

    std::vector<ItemLotRow> rows(item_lot.row_count);
    const auto row_base = table + item_lot.first_offset;
    if (!process.read_bytes(row_base, rows.data(), rows.size() * sizeof(ItemLotRow)) ||
        drop_lot_table(process) != table) return std::nullopt;

    DropLots result{table, {}, {}};
    for (std::size_t row_index = 0; row_index < rows.size(); ++row_index) {
        auto& row = rows[row_index];
        if (row.acquisition_flag > 0 || row.cumulative_flag > 0 || row.cumulative_limit ||
            row.cumulative_reset_flags || row.clear_count != -1 ||
            std::ranges::any_of(row.cumulative_weights, [](auto weight) { return weight != 0; }))
            continue;

        bool has_item = false;
        bool has_invalid_slot = false;
        for (unsigned slot = 0; slot < slot_count; ++slot) {
            if (!row.weights[slot]) continue;
            const bool empty = row.items[slot] == 0 && row.quantities[slot] == 0;
            const bool item = row.quantities[slot] &&
                              valid_item(equipment_rows, row.items[slot], row.categories[slot]);
            if (row.slot_flags[slot] > 0 || (!empty && !item)) {
                has_invalid_slot = true;
                break;
            }
            has_item |= item;
        }
        if (!has_item || has_invalid_slot) continue;

        // In an ordinary lot, a weighted empty slot competes with real drops.
        // Removing its base weight keeps the odds between its items intact.
        for (unsigned slot = 0; slot < slot_count; ++slot) {
            if (row.items[slot] || !row.weights[slot]) continue;
            const auto address = row_base + row_index * sizeof(ItemLotRow) +
                                 offsetof(ItemLotRow, weights) + slot * sizeof(std::uint16_t);
            result.empty_weights.push_back({address, row.weights[slot]});
            row.weights[slot] = 0;
        }
    }
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(rows.data());
    result.applied_rows.assign(bytes, bytes + rows.size() * sizeof(ItemLotRow));
    return result;
}

DropLotState inspect_drop_lots(const Process& process, const DropLots& previous) {
    const auto table = drop_lot_table(process);
    if (!table || !read_param_rows(process, table, item_lot)) return DropLotState::unavailable;
    if (table != previous.table)
        return drop_lot_table(process) == table ? DropLotState::replaced : DropLotState::unavailable;

    // The game may reuse a table address after a load. Compare the whole row
    // block once, including item IDs and conditions, before retaining any claim.
    const auto base = table + item_lot.first_offset;
    constexpr auto size = item_lot.row_count * sizeof(ItemLotRow);
    auto rows = std::make_unique_for_overwrite<std::uint8_t[]>(size);
    if (previous.applied_rows.size() != size || previous.empty_weights.empty() ||
        !process.read_bytes(base, rows.get(), size) || drop_lot_table(process) != table)
        return DropLotState::unavailable;
    if (std::memcmp(rows.get(), previous.applied_rows.data(), size) == 0) return DropLotState::applied;

    for (const auto& weight : previous.empty_weights) {
        const auto offset = weight.address - base;
        if (offset > size - sizeof(weight.weight)) return DropLotState::changed;
        std::uint16_t current{};
        std::memcpy(&current, rows.get() + offset, sizeof(current));
        if (current != weight.weight) return DropLotState::changed;
    }
    return DropLotState::original;
}

}
