#include "inventory_sale.hpp"
#include "game_params.hpp"

#include <algorithm>
#include <cstring>
#include <map>
#include <string_view>
#include <unordered_set>
#include <utility>

namespace ds3 {
namespace {

struct SaleParam {
    std::string_view type;
    unsigned price;
    unsigned listed;
    unsigned discardable;
    std::uint8_t listed_mask;
    std::uint8_t discardable_mask;
};

// Fields read by the 1.15.2 merchant's price and eligibility routines.
constexpr SaleParam sale_params[]{
    {"EQUIP_PARAM_WEAPON_ST", 0x1c, 0x104, 0x105, 0x80, 0x02},
    {"EQUIP_PARAM_PROTECTOR_ST", 0x1c, 0xd8, 0xdf, 0x01, 0x01},
    {"EQUIP_PARAM_ACCESSORY_ST", 0x14, 0x3c, 0x3c, 0x01, 0x08},
};
constexpr unsigned weapon_material_set = 0x58;

constexpr bool live_entry(const InventoryEntry& entry) {
    return entry.handle && entry.handle != UINT32_MAX && entry.quantity && entry.quantity <= 999999 &&
           valid_inventory_id(entry.item_id);
}

bool is_equipped(const CarriedInventory& inventory, std::size_t slot) {
    return std::ranges::find(inventory.equipped, static_cast<int>(slot)) != inventory.equipped.end();
}

struct SaleCopies {
    const SaleLine* line;
    std::unordered_set<std::uint32_t> handles;
    std::vector<SaleSlot> unequipped;
    std::optional<SaleSlot> retained;
    unsigned equipped_count{};
};

} // namespace

void SalePrices::refresh(const Process& process) {
    for (unsigned category = 0; category < tables_.size(); ++category) {
        const auto address = param_table(process, category);
        auto& cached = tables_[category];
        if (cached.address == address) continue;
        cached = {};
        if (!address) continue;
        const auto layout = sale_params[category];
        const auto row_count = process.read<std::uint16_t>(address + 0x0a).value_or(0);
        const auto type_offset = process.read<std::uint64_t>(address + 0x10).value_or(0);
        constexpr auto rows_offset = 0x40;
        const auto headers_end = rows_offset + row_count * sizeof(ParamRowHeader);
        if (!row_count || row_count > 8192 || type_offset <= headers_end || type_offset > 8 * 1024 * 1024 ||
            process.read<std::uint8_t>(address + 0x2d) != 0x85)
            continue;

        std::array<char, 40> type{};
        if (!process.read_bytes(address + type_offset, type.data(), layout.type.size() + 1) ||
            std::string_view(type.data(), layout.type.size()) != layout.type || type[layout.type.size()] != '\0')
            continue;
        std::vector<ParamRowHeader> headers(row_count);
        if (!process.read_bytes(address + rows_offset, headers.data(), row_count * sizeof(ParamRowHeader)))
            continue;
        const auto start = headers.front().offset;
        const auto fields_end = std::max(layout.price + sizeof(int),
                                         static_cast<std::size_t>(std::max(layout.listed, layout.discardable) + 1));
        if (start < headers_end || headers.back().offset < start || headers.back().offset >= type_offset ||
            fields_end > type_offset - headers.back().offset)
            continue;
        std::vector<std::uint8_t> data(headers.back().offset + fields_end - start);
        if (!process.read_bytes(address + start, data.data(), data.size()) || param_table(process, category) != address)
            continue;

        std::vector<Price> rows;
        rows.reserve(row_count);
        std::int32_t prior_id = -1;
        std::uint64_t prior_end = start;
        for (const auto& header : headers) {
            if (header.id <= prior_id || header.offset < prior_end || header.offset > headers.back().offset) break;
            prior_id = header.id;
            prior_end = header.offset + fields_end;
            const auto* row = data.data() + (header.offset - start);
            int price{};
            std::memcpy(&price, row + layout.price, sizeof(price));
            if (!(row[layout.listed] & layout.listed_mask) || !(row[layout.discardable] & layout.discardable_mask) ||
                price < 0 || price > inventory_soul_limit) price = -1;
            auto rarity = WeaponRarity::ordinary;
            if (category == 0) {
                std::int32_t material_set{};
                std::memcpy(&material_set, row + weapon_material_set, sizeof(material_set));
                rarity = weapon_rarity(material_set);
            }
            rows.push_back({static_cast<std::uint32_t>(header.id), {price, rarity}});
        }
        if (rows.size() == row_count) cached = {address, std::move(rows)};
    }
}

SaleTerms SalePrices::lookup(std::uint32_t id) const {
    if (!inventory_equipment(id)) return {};
    const auto category = id >> 28;
    auto param_id = id & 0x0fff'ffffu;
    if (category < 2) param_id -= param_id % 100;
    const auto& rows = tables_[category].rows;
    const auto where = std::ranges::lower_bound(rows, param_id, {}, &Price::id);
    return where != rows.end() && where->id == param_id ? where->terms : SaleTerms{};
}

std::vector<InventoryGroup> group_inventory(const CarriedInventory& inventory, const SalePrices& prices) {
    std::map<std::uint32_t, InventoryGroup> groups;
    std::unordered_set<std::uint64_t> equipment_handles;
    std::unordered_set<std::uint32_t> ambiguous_equipment;
    for (std::size_t i = 0; i < inventory.entries.size(); ++i) {
        const auto& entry = inventory.entries[i];
        if (!live_entry(entry)) continue;
        auto& group = groups[entry.item_id];
        group.id = entry.item_id;
        ++group.copies;
        const bool equipped = is_equipped(inventory, i);
        if (equipped) ++group.equipped;
        const bool equipment = inventory_equipment(entry.item_id);
        group.units += equipment ? 1 : entry.quantity;
        if (equipment) {
            const auto key = (static_cast<std::uint64_t>(entry.item_id) << 32) | entry.handle;
            if (entry.quantity != 1 || !equipment_handles.insert(key).second) ambiguous_equipment.insert(entry.item_id);
            else if (!equipped) ++group.sellable;
        }
    }
    std::vector<InventoryGroup> rows;
    rows.reserve(groups.size());
    for (auto& [id, group] : groups) {
        const auto terms = prices.lookup(id);
        group.price = terms.price;
        group.rarity = terms.rarity;
        group.sellable = group.price >= 0 && !ambiguous_equipment.contains(id)
                       ? std::min(group.sellable, group.copies - 1) : 0;
        rows.push_back(group);
    }
    return rows;
}

std::vector<SaleLine> bulk_sale_lines(std::span<const InventoryGroup> items, bool include_rare) {
    std::vector<SaleLine> lines;
    for (const auto& item : items)
        if (can_bulk_select(item, include_rare)) lines.push_back({item, item.sellable});
    return lines;
}

SaleTotals sale_totals(std::span<const SaleLine> lines) {
    SaleTotals totals;
    for (const auto& line : lines) {
        totals.quantity += line.quantity;
        totals.souls += static_cast<std::int64_t>(line.item.price) * line.quantity;
    }
    return totals;
}

std::optional<std::vector<SaleCopy>> plan_inventory_sale(const CarriedInventory& inventory,
                                                        std::span<const SaleLine> lines) {
    if (lines.empty() || lines.size() > inventory.entries.size()) return std::nullopt;
    std::map<std::uint32_t, SaleCopies> by_id;
    for (const auto& line : lines) {
        const auto& item = line.item;
        if (!inventory_equipment(item.id) || item.price < 0 || item.price > inventory_soul_limit || !line.quantity ||
            line.quantity > item.sellable || line.quantity >= item.copies || item.copies > inventory.entries.size() ||
            !by_id.emplace(item.id, SaleCopies{&line, {}, {}, {}, 0}).second)
            return std::nullopt;
    }
    for (std::size_t i = 0; i < inventory.entries.size(); ++i) {
        const auto& entry = inventory.entries[i];
        const auto found = by_id.find(entry.item_id);
        if (found == by_id.end() || !live_entry(entry)) continue;
        auto& copies = found->second;
        if (entry.quantity != 1 || !copies.handles.insert(entry.handle).second) return std::nullopt;
        const SaleSlot slot{static_cast<std::uint32_t>(i), entry.handle};
        if (is_equipped(inventory, i)) {
            ++copies.equipped_count;
            if (!copies.retained) copies.retained = slot;
        } else {
            copies.unequipped.push_back(slot);
        }
    }
    std::vector<SaleCopy> plan;
    for (const auto& [id, copies] : by_id) {
        const auto& [item, quantity] = *copies.line;
        const auto available = copies.unequipped.size();
        const auto kept = copies.retained ? 0u : 1u;
        if (copies.handles.size() != item.copies || copies.equipped_count != item.equipped || quantity + kept > available)
            return std::nullopt;
        const auto retained = copies.retained ? *copies.retained : copies.unequipped.front();
        for (unsigned i = 0; i < quantity; ++i)
            plan.push_back({copies.unequipped[available - i - 1], retained, id, item.price});
    }
    // Process higher slots before lower ones even when different items are included.
    std::ranges::sort(plan, std::ranges::greater{}, [](const SaleCopy& copy) { return copy.sold.index; });
    return plan;
}

std::optional<SaleTotals> verify_sold_copies(const CarriedInventory& after, std::span<const SaleLine> lines,
                                            std::span<const SaleCopy> plan) {
    struct Holdings {
        std::unordered_set<std::uint32_t> handles;
        unsigned missing{};
    };
    std::map<std::uint32_t, Holdings> items;
    for (const auto& line : lines) items.try_emplace(line.item.id);
    for (const auto& entry : after.entries) {
        const auto found = items.find(entry.item_id);
        if (found == items.end() || !live_entry(entry)) continue;
        if (entry.quantity != 1 || !found->second.handles.insert(entry.handle).second) return std::nullopt;
    }
    SaleTotals totals;
    bool stopped = false;
    for (const auto& copy : plan) {
        auto& item = items[copy.item_id];
        if (!item.handles.contains(copy.retained.handle)) return std::nullopt;
        if (item.handles.contains(copy.sold.handle)) {
            stopped = true;
            continue;
        }
        if (stopped) return std::nullopt;
        ++item.missing;
        ++totals.quantity;
        totals.souls += copy.unit_price;
    }
    for (const auto& line : lines) {
        const auto& item = items[line.item.id];
        if (item.handles.size() + item.missing != line.item.copies) return std::nullopt;
    }
    return totals;
}

} // namespace ds3
