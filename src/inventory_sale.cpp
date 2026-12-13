#include "inventory_sale.hpp"
#include "game_params.hpp"

#include <algorithm>
#include <cstring>
#include <map>
#include <string_view>
#include <unordered_map>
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

// Table index 3 holds goods and spells (inventory type 4). Ammunition uses table 0.
constexpr SaleParam sale_params[]{
    {"EQUIP_PARAM_WEAPON_ST", 0x1c, 0x104, 0x105, 0x80, 0x02},
    {"EQUIP_PARAM_PROTECTOR_ST", 0x1c, 0xd8, 0xdf, 0x01, 0x01},
    {"EQUIP_PARAM_ACCESSORY_ST", 0x14, 0x3c, 0x3c, 0x01, 0x08},
    {"EQUIP_PARAM_GOODS_ST", 0x10, 0x45, 0x45, 0x10, 0x08},
};
constexpr unsigned weapon_material_set = 0x58;
constexpr unsigned weapon_category = 0xe2;
constexpr unsigned max_param_size = 8 * 1024 * 1024;
constexpr unsigned max_item_units = 999999;

constexpr bool live_entry(const InventoryEntry& entry) {
    return entry.handle && entry.handle != UINT32_MAX && entry.quantity && entry.quantity <= max_item_units &&
           valid_inventory_id(entry.item_id);
}

bool is_equipped(const CarriedInventory& inventory, std::size_t slot) {
    return std::ranges::find(inventory.equipped, static_cast<int>(slot)) != inventory.equipped.end();
}

// The full ID includes infusion and reinforcement. Only price lookup normalizes an ID.
// Preview and submission share the same count, stack and equipped-slot rules.
std::map<std::uint32_t, InventoryGroup> index_inventory(const CarriedInventory& inventory) {
    std::map<std::uint32_t, InventoryGroup> groups;
    std::unordered_set<std::uint64_t> handles;
    std::unordered_set<std::uint32_t> ambiguous;
    for (std::size_t i = 0; i < inventory.entries.size(); ++i) {
        const auto& entry = inventory.entries[i];
        if (!live_entry(entry)) continue;
        auto& group = groups[entry.item_id];
        group.id = entry.item_id;
        ++group.copies;
        const bool equipment = inventory_equipment(entry.item_id);
        const auto key = (static_cast<std::uint64_t>(entry.item_id) << 32) | entry.handle;
        const unsigned units = equipment ? 1 : entry.quantity;
        group.units += units;
        if ((equipment && entry.quantity != 1) || !handles.insert(key).second || group.units > max_item_units)
            ambiguous.insert(entry.item_id);
        if (is_equipped(inventory, i)) ++group.equipped;
        else if (group.units <= max_item_units) group.sellable += units;
    }
    for (auto& [id, group] : groups) {
        if (ambiguous.contains(id)) group.sellable = 0;
        else if (!group.equipped) --group.sellable;
    }
    return groups;
}

} // namespace

void SalePrices::refresh(const Process& process) {
    static_assert(std::size(sale_params) == std::tuple_size_v<decltype(tables_)>);
    for (unsigned index = 0; index < tables_.size(); ++index) {
        const auto address = param_table(process, index);
        auto& cached = tables_[index];
        if (address && cached.address == address) continue;
        cached = {};
        if (!address) continue;
        const auto type_offset = process.read<std::uint64_t>(address + 0x10).value_or(0);
        if (type_offset < 0x40 || type_offset > max_param_size) continue;
        std::vector<std::uint8_t> data(type_offset + sale_params[index].type.size() + 1);
        if (process.read_bytes(address, data.data(), data.size()) && param_table(process, index) == address &&
            load_table(index, data))
            cached.address = address;
    }
}

bool SalePrices::load_table(unsigned index, std::span<const std::uint8_t> data) {
    if (index >= tables_.size()) return false;
    tables_[index] = {};
    constexpr auto rows_offset = 0x40;
    if (data.size() < rows_offset || data[0x2d] != 0x85) return false;
    const auto& layout = sale_params[index];
    std::uint16_t row_count{};
    std::uint64_t type_offset{};
    std::memcpy(&row_count, data.data() + 0x0a, sizeof(row_count));
    std::memcpy(&type_offset, data.data() + 0x10, sizeof(type_offset));
    const auto headers_end = rows_offset + row_count * sizeof(ParamRowHeader);
    if (!row_count || row_count > 8192 || type_offset <= headers_end || type_offset > max_param_size ||
        type_offset + layout.type.size() >= data.size() ||
        std::memcmp(data.data() + type_offset, layout.type.data(), layout.type.size() + 1) != 0)
        return false;

    const auto fields_end = std::max(layout.price + sizeof(int),
        static_cast<std::size_t>(std::max(layout.listed, layout.discardable) + 1));
    std::vector<Price> rows;
    rows.reserve(row_count);
    std::int32_t prior_id = -1;
    std::uint64_t prior_end = headers_end;
    for (unsigned i = 0; i < row_count; ++i) {
        ParamRowHeader header{};
        std::memcpy(&header, data.data() + rows_offset + i * sizeof(header), sizeof(header));
        if (header.id <= prior_id || header.offset < prior_end || header.offset >= type_offset ||
            fields_end > type_offset - header.offset) return false;
        prior_id = header.id;
        prior_end = header.offset + fields_end;
        const auto* row = data.data() + header.offset;
        int price{};
        std::memcpy(&price, row + layout.price, sizeof(price));
        if (!(row[layout.listed] & layout.listed_mask) || !(row[layout.discardable] & layout.discardable_mask) ||
            (index == 3 && (row[0x45] & 0x04)) || price <= 0 || price > inventory_soul_limit) price = -1;
        SaleTerms terms{price, WeaponRarity::ordinary};
        if (index == 0) {
            const auto kind = row[weapon_category];
            const bool ammo = kind == 13 || kind == 14;
            if (ammo != (sale_category(header.id) == SaleCategory::ammunition)) terms.price = -1;
            if (!ammo) {
                terms.shield = kind == 12;
                std::int32_t material_set{};
                std::memcpy(&material_set, row + weapon_material_set, sizeof(material_set));
                terms.rarity = weapon_rarity(material_set);
            }
        }
        rows.push_back({static_cast<std::uint32_t>(header.id), terms});
    }
    tables_[index].rows = std::move(rows);
    return true;
}

SaleTerms SalePrices::lookup(std::uint32_t id) const {
    if (!valid_inventory_id(id)) return {};
    const auto category = id >> 28;
    auto param_id = id & 0x0fff'ffffu;
    if (category < 2 && inventory_equipment(id)) param_id -= param_id % 100;
    const auto& rows = tables_[category == 4 ? 3 : category].rows;
    const auto where = std::ranges::lower_bound(rows, param_id, {}, &Price::id);
    return where != rows.end() && where->id == param_id ? where->terms : SaleTerms{};
}

std::vector<InventoryGroup> group_inventory(const CarriedInventory& inventory, const SalePrices& prices) {
    auto groups = index_inventory(inventory);
    std::vector<InventoryGroup> rows;
    rows.reserve(groups.size());
    for (auto& [id, group] : groups) {
        const auto terms = prices.lookup(id);
        group.price = terms.price;
        group.rarity = terms.rarity;
        group.shield = terms.shield;
        if (group.price <= 0) group.sellable = 0;
        rows.push_back(group);
    }
    return rows;
}

std::vector<SaleLine> bulk_sale_lines(std::span<const InventoryGroup> items, bool include_rare, SaleCategory category) {
    std::vector<SaleLine> lines;
    for (const auto& item : items)
        if (can_bulk_select(item, include_rare, category)) lines.push_back({item, item.sellable});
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
    struct Selection {
        unsigned remaining;
        int price;
        std::optional<SaleSlot> retained;
    };
    const auto groups = index_inventory(inventory);
    std::map<std::uint32_t, Selection> selected;
    for (const auto& [item, quantity] : lines) {
        const auto found = groups.find(item.id);
        if (found == groups.end() || item.price <= 0 || item.price > inventory_soul_limit || !quantity ||
            quantity > item.sellable || found->second.units != item.units || found->second.copies != item.copies ||
            found->second.equipped != item.equipped || found->second.sellable != item.sellable ||
            !selected.emplace(item.id, Selection{quantity, item.price, {}}).second)
            return std::nullopt;
    }
    // Prefer an equipped slot as the survivor. Otherwise keep the lowest live slot.
    for (std::size_t i = 0; i < inventory.entries.size(); ++i) {
        const auto& entry = inventory.entries[i];
        const auto found = selected.find(entry.item_id);
        if (found == selected.end() || !live_entry(entry)) continue;
        auto& keep = found->second.retained;
        if (!keep || is_equipped(inventory, i)) keep = SaleSlot{static_cast<std::uint32_t>(i), entry.handle};
    }
    std::vector<SaleCopy> plan;
    // Descending order guarantees that a partially sold survivor is reduced last.
    for (std::size_t i = inventory.entries.size(); i-- > 0;) {
        const auto& entry = inventory.entries[i];
        const auto found = selected.find(entry.item_id);
        if (found == selected.end() || !found->second.remaining || !live_entry(entry) || is_equipped(inventory, i)) continue;
        auto& [remaining, price, retained] = found->second;
        if (!retained) return std::nullopt;
        const auto available = entry.quantity - (retained->index == i ? 1u : 0u);
        const auto quantity = std::min(remaining, available);
        if (!quantity) continue;
        plan.push_back({{static_cast<std::uint32_t>(i), entry.handle}, *retained, entry.item_id, price,
                        entry.quantity, quantity});
        remaining -= quantity;
    }
    for (const auto& [id, selection] : selected)
        if (selection.remaining) return std::nullopt;
    return plan;
}

std::optional<SaleTotals> verify_sold_copies(const CarriedInventory& after, std::span<const SaleLine> lines,
                                            std::span<const SaleCopy> plan, std::optional<unsigned> sold) {
    struct Holdings {
        std::unordered_map<std::uint32_t, unsigned> quantities;
        std::uint64_t units{};
        unsigned removed_units{};
        unsigned removed_slots{};
    };
    std::map<std::uint32_t, Holdings> items;
    for (const auto& line : lines) items.try_emplace(line.item.id);
    for (const auto& entry : after.entries) {
        const auto found = items.find(entry.item_id);
        if (found == items.end() || !live_entry(entry)) continue;
        auto& item = found->second;
        if ((inventory_equipment(entry.item_id) && entry.quantity != 1) ||
            !item.quantities.emplace(entry.handle, entry.quantity).second) return std::nullopt;
        item.units += entry.quantity;
    }
    SaleTotals totals;
    bool unchanged_slot = false;
    for (const auto& copy : plan) {
        auto& item = items[copy.item_id];
        if (!item.quantities.contains(copy.retained.handle)) return std::nullopt;
        const auto slot = item.quantities.find(copy.sold.handle);
        const unsigned left = slot == item.quantities.end() ? 0 : slot->second;
        if (left == copy.before) {
            unchanged_slot = true;
            continue;
        }
        // The merchant can skip a protected or unchanged slot. Without its completion
        // count (timeout), accept only a contiguous prefix of the planned sale.
        if ((!sold && unchanged_slot) || copy.quantity > copy.before || left != copy.before - copy.quantity)
            return std::nullopt;
        if (!left) ++item.removed_slots;
        item.removed_units += copy.quantity;
        totals.quantity += copy.quantity;
        totals.souls += static_cast<std::int64_t>(copy.unit_price) * copy.quantity;
    }
    for (const auto& line : lines) {
        const auto& item = items[line.item.id];
        if (item.quantities.size() + item.removed_slots != line.item.copies || item.removed_units > line.quantity ||
            item.units + item.removed_units != line.item.units || !item.units) return std::nullopt;
    }
    if (sold && totals.quantity != *sold) return std::nullopt;
    return totals;
}

} // namespace ds3
