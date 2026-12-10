#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace ds3 {

class Process;

inline constexpr std::uint32_t carried_inventory_offset = 0x3d0;
inline constexpr std::uint32_t equipment_data_offset = 0x228;
inline constexpr std::uint32_t equipped_slots_offset = equipment_data_offset + 0x24;
inline constexpr unsigned equipped_slot_count = 22;
inline constexpr int inventory_soul_limit = 999999999;

struct InventoryEntry {
    std::uint32_t handle;
    std::uint32_t item_id;
    std::uint32_t quantity;
    std::uint32_t display_order;

    bool operator==(const InventoryEntry&) const = default;
};

using EquippedSlots = std::array<int, equipped_slot_count>;

struct CarriedInventory {
    std::vector<InventoryEntry> entries;
    EquippedSlots equipped;
    int souls{};
};

struct InventoryOwner {
    unsigned long pid{};
    std::uintptr_t player{};
    std::uintptr_t attributes{};

    bool operator==(const InventoryOwner&) const = default;
};

enum class WeaponRarity { ordinary, rare, unknown };

struct SaleTerms {
    int price = -1;
    WeaponRarity rarity = WeaponRarity::unknown;
};

struct InventoryGroup {
    std::uint32_t id{};
    std::uint64_t units{};
    unsigned copies{};
    unsigned equipped{};
    unsigned sellable{};
    int price = -1;
    WeaponRarity rarity = WeaponRarity::ordinary;

    bool operator==(const InventoryGroup&) const = default;
};

struct InventoryView {
    InventoryOwner owner;
    std::vector<InventoryGroup> rows;

    bool operator==(const InventoryView&) const = default;
};

struct SaleLine {
    InventoryGroup item;
    unsigned quantity{};
};

struct SaleRequest {
    InventoryOwner owner;
    std::vector<SaleLine> lines;
};

struct SaleTotals {
    unsigned quantity{};
    std::int64_t souls{};
};

struct SaleSlot {
    std::uint32_t index;
    std::uint32_t handle;
};

struct SaleCopy {
    SaleSlot sold;
    SaleSlot retained;
    std::uint32_t item_id;
    int unit_price;
};

struct SaleExecution {
    bool launched{};
    std::optional<unsigned> sold;
};

constexpr bool inventory_equipment(std::uint32_t id) {
    return id >= 0x00070000 && (id >> 28) <= 2;
}

constexpr bool valid_inventory_id(std::uint32_t id) {
    const auto category = id >> 28;
    const auto param_id = id & 0x0fff'ffffu;
    return (category <= 2 || category == 4) && param_id && param_id != 0x0fff'ffffu;
}

constexpr WeaponRarity weapon_rarity(std::int32_t material_set) {
    // Steam 1.15.2 uses 2000 for Titanite Scale and 2200 for Twinkling Titanite.
    if (material_set == 2000 || material_set == 2200) return WeaponRarity::rare;
    if (material_set >= 0 && material_set <= 1500 && material_set % 100 == 0) return WeaponRarity::ordinary;
    return WeaponRarity::unknown;
}

constexpr bool can_bulk_select(const InventoryGroup& item, bool include_rare) {
    return item.sellable && inventory_equipment(item.id) && item.price >= 0 &&
           (item.rarity == WeaponRarity::ordinary || (include_rare && item.rarity == WeaponRarity::rare));
}

std::optional<CarriedInventory> read_carried_inventory(const Process& process, std::uintptr_t attributes);

class SalePrices {
public:
    void refresh(const Process& process);
    SaleTerms lookup(std::uint32_t id) const;

private:
    struct Price {
        std::uint32_t id;
        SaleTerms terms;
    };
    struct Table {
        std::uintptr_t address{};
        std::vector<Price> rows;
    };
    std::array<Table, 3> tables_;
};

std::vector<InventoryGroup> group_inventory(const CarriedInventory& inventory, const SalePrices& prices);
std::vector<SaleLine> bulk_sale_lines(std::span<const InventoryGroup> items, bool include_rare);
SaleTotals sale_totals(std::span<const SaleLine> lines);
std::optional<std::vector<SaleCopy>> plan_inventory_sale(const CarriedInventory& inventory, std::span<const SaleLine> lines);
std::optional<SaleTotals> verify_sold_copies(const CarriedInventory& after, std::span<const SaleLine> lines,
                                            std::span<const SaleCopy> plan);

bool verify_inventory_sale(const Process& process);
SaleExecution execute_inventory_sale(const Process& process, const InventoryOwner& owner, std::span<const SaleCopy> plan,
                                     std::int64_t total_price);

} // namespace ds3
