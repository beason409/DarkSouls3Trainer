#include "inventory_sale.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <windows.h>

extern "C" const std::uint8_t Ds3InventorySaleStart[], Ds3InventorySaleEnd[];

namespace {

using namespace ds3;
constexpr std::uint32_t weapon = 0x00109208;
constexpr std::uint32_t rare_weapon = 0x005f5e12;
constexpr std::uint32_t goods = 0x40000136;
constexpr std::uint32_t spell = 0x40124f80;
constexpr std::uint32_t ring = 0x20002710;
constexpr std::uint32_t armor = 0x1121eac0;
constexpr std::uint32_t arrow = 0x00061a80;
constexpr int goods_price = 10;
constexpr int unit_price = 115;
constexpr int rare_price = 500;

struct Parameters {
    std::uintptr_t* world;
    std::uintptr_t* game_data;
    std::uintptr_t* manager;
    std::uintptr_t player;
    std::uintptr_t attributes;
    const InventoryEntry* (*read_slot)(std::uintptr_t, unsigned);
    int (*price)(const std::uint32_t*);
    bool (*allowed)(unsigned, std::uint32_t);
    int (*slot_status)(std::uintptr_t, unsigned, int);
    int (*adjust)(std::uintptr_t, unsigned, int, int, bool, bool);
    void (*wallet)(std::uintptr_t, int);
    int limit;
    unsigned quantity;
    std::int64_t total_price;
    std::array<SaleCopy, 5> copies;
};
static_assert(offsetof(Parameters, copies) == 0x68);

template<class T> std::uintptr_t address(const T* p) {
    return reinterpret_cast<std::uintptr_t>(p);
}

template<class T> void put(auto& memory, std::size_t offset, T value) {
    std::memcpy(memory.data() + offset, &value, sizeof(value));
}

// A single synthetic row with a real PARAM header. No game files needed.
auto table(const char* type, unsigned id, int price, unsigned price_offset) {
    std::array<std::uint8_t, 0x240> data{};
    put(data, 0x0a, std::uint16_t{1});
    put(data, 0x10, std::uint64_t{0x200});
    data[0x2d] = 0x85;
    put(data, 0x40, id & 0x0fffffffu);
    put(data, 0x48, std::uint64_t{0x60});
    put(data, 0x60 + price_offset, price);
    std::memcpy(data.data() + 0x200, type, std::strlen(type) + 1);
    return data;
}

struct Fixture {
    std::array<std::uint8_t, 0x88> world{};
    std::array<std::uint8_t, 0x60> game_data{};
    std::array<std::uint8_t, 0x28> settings{};
    std::array<std::uint8_t, 0xb20> manager{};
    std::array<std::uint8_t, 0x1f98> player{};
    std::array<std::uint8_t, 0x20> modules{};
    std::array<std::uint8_t, 0xdc> stats{};
    std::array<std::uint8_t, 0x3e0> attributes{};
    std::uintptr_t world_pointer = address(world.data());
    std::uintptr_t game_data_pointer = address(game_data.data());
    std::uintptr_t manager_pointer = address(manager.data());
    std::array<InventoryEntry, 5> entries{{{10, weapon, 1, 0}, {20, weapon, 1, 0}, {30, rare_weapon, 1, 0},
                                           {40, rare_weapon, 1, 0}, {50, goods, 50, 0}}};
    unsigned blocked_slot = UINT32_MAX;
    unsigned unreduced_slot = UINT32_MAX;
    unsigned adjustments{};
    bool wrong_arguments = false;

    Fixture() {
        put(world, 0x80, address(player.data()));
        put(game_data, 0x10, address(attributes.data()));
        put(game_data, 0x58, address(settings.data()));
        put(player, 0x1f90, address(modules.data()));
        put(modules, 0x18, address(stats.data()));
        put(stats, 0xd8, 100);
        put(attributes, 0x74, 50);
        settings[0x20] = 1;
    }

    int balance() const {
        int souls;
        std::memcpy(&souls, attributes.data() + 0x74, sizeof(souls));
        return souls;
    }
};

Fixture* current;

const InventoryEntry* read_slot(std::uintptr_t inventory, unsigned slot) {
    if (inventory != address(current->attributes.data()) + carried_inventory_offset) current->wrong_arguments = true;
    if (slot >= current->entries.size() || !current->entries[slot].quantity) return nullptr;
    return &current->entries[slot];
}

int price(const std::uint32_t* id) {
    if (*id == weapon) return unit_price;
    if (*id == rare_weapon) return rare_price;
    if (*id == goods) return goods_price;
    if (*id == arrow) return 1;
    if (*id == spell) return 100;
    if (*id == ring || *id == armor) return 80;
    return -1;
}

bool allowed(unsigned category, std::uint32_t id) {
    if ((category & 0x0fffffffu) || (id & 0xf0000000u)) return false;
    const auto full = category | id;
    return price(&full) > 0;
}

int slot_status(std::uintptr_t equipment, unsigned slot, int kind) {
    if (equipment != address(current->attributes.data()) + equipment_data_offset || kind) current->wrong_arguments = true;
    return slot == current->blocked_slot ? 1 : 0;
}

int adjust(std::uintptr_t equipment, unsigned slot, int amount, int other, bool storage, bool notify) {
    ++current->adjustments;
    if (equipment != address(current->attributes.data()) + equipment_data_offset || slot >= current->entries.size() ||
        amount >= 0 || static_cast<unsigned>(-amount) > current->entries[slot].quantity || other || storage || !notify) {
        current->wrong_arguments = true;
        return 0;
    }
    if (slot == current->unreduced_slot) return 0;
    auto& entry = current->entries[slot];
    entry.quantity -= static_cast<unsigned>(-amount);
    const auto left = entry.quantity;
    if (!left) entry = {};
    return static_cast<int>(left);
}

void wallet(std::uintptr_t attributes, int amount) {
    if (attributes != address(current->attributes.data())) current->wrong_arguments = true;
    put(current->attributes, 0x74, amount);
}

Parameters params(Fixture& fixture) {
    return {&fixture.world_pointer, &fixture.game_data_pointer, &fixture.manager_pointer, address(fixture.player.data()),
            address(fixture.attributes.data()), read_slot, price, allowed, slot_status, adjust, wallet,
            inventory_soul_limit, 2, unit_price + rare_price,
            {{{{3, 40}, {2, 30}, rare_weapon, rare_price}, {{1, 20}, {0, 10}, weapon, unit_price}}}};
}

} // namespace

int main() {
    int failures{};
    auto check = [&](bool passed, const char* message) {
        if (passed) return;
        std::fprintf(stderr, "%s\n", message);
        ++failures;
    };

    const auto size = address(Ds3InventorySaleEnd) - address(Ds3InventorySaleStart);
    if (!size || size > 4096) return 1;
    auto* code = VirtualAlloc(nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!code) return 1;
    std::memcpy(code, Ds3InventorySaleStart, size);
    DWORD old{};
    if (!VirtualProtect(code, size, PAGE_EXECUTE_READ, &old) || !FlushInstructionCache(GetCurrentProcess(), code, size))
        return 1;
    const auto run = reinterpret_cast<unsigned (*)(Parameters*)>(code);
    const auto exercise = [&](auto change, unsigned count, int earnings, const char* description) {
        Fixture fixture;
        current = &fixture;
        auto parameters = params(fixture);
        change(fixture, parameters);
        const int before = fixture.balance();
        check(run(&parameters) == count && fixture.balance() == before + earnings &&
              fixture.entries[0].quantity == 1 && fixture.entries[2].quantity == 1 &&
              fixture.entries[4].quantity == 50 && !fixture.wrong_arguments,
              description);
        return fixture.entries;
    };
    auto after = exercise([](auto&, auto&) {}, 2, unit_price + rare_price, "Use the separate prices for a mixed sale.");
    check(!after[1].quantity && !after[3].quantity, "The exact requested copies must be removed.");
    after = exercise([](auto& f, auto&) { f.blocked_slot = 1; }, 1, rare_price, "Stop before a copy equipped during the sale.");
    check(after[1].quantity == 1 && !after[3].quantity, "Leave the equipped copy and report only the earlier sale.");
    exercise([](auto& f, auto&) { f.unreduced_slot = 3; }, 0, 0, "Do not credit when the native call left the copy in place.");
    exercise([](auto& f, auto&) { f.entries[2].handle = 99; }, 0, 0, "Require the exact retained copy before selling.");
    exercise([](auto&, auto& p) { p.copies[0].item_id = goods; }, 0, 0, "Reject a mismatched goods price.");
    exercise([](auto&, auto& p) { p.copies[0].item_id = arrow; }, 0, 0, "Reject a mismatched ammo price.");
    exercise([](auto&, auto& p) { ++p.copies[0].unit_price; }, 0, 0, "Stop if the native price changed.");
    exercise([](auto& f, auto&) { f.manager[0xb1c] = 1; }, 0, 0, "Stop if the original offline session changed.");
    exercise([](auto& f, auto&) { put(f.world, 0x80, std::uintptr_t{}); }, 0, 0, "Stop if the character changed.");
    exercise([](auto& f, auto&) { put(f.attributes, 0x74, inventory_soul_limit - rare_price); }, 0, 0,
             "Check the total against the wallet limit before removing even the first copy.");
    const auto stack_case = [&](std::uint32_t id, unsigned before, unsigned amount, unsigned expected,
                                auto change, const char* description) {
        Fixture fixture;
        current = &fixture;
        fixture.entries[4] = {50, id, before, 0};
        auto p = params(fixture);
        p.quantity = 1;
        p.copies[0] = {{4, 50}, {4, 50}, id, price(&id), before, amount};
        p.total_price = static_cast<std::int64_t>(amount) * price(&id);
        change(fixture, p);
        const auto original = fixture.entries[4].quantity;
        const auto balance = fixture.balance();
        check(run(&p) == expected && !fixture.wrong_arguments && fixture.entries[4].quantity == original - expected &&
              fixture.balance() == balance + static_cast<int>(expected) * price(&id) &&
              (!expected || fixture.adjustments == 1), description);
    };
    const auto no_change = [](auto&, auto&) {};
    stack_case(goods, 50, 49, 49, no_change, "Sell 49 of 50 goods in one merchant operation.");
    stack_case(goods, 50, 3, 3, no_change, "Allow a smaller manually selected amount.");
    stack_case(arrow, 99, 98, 98, no_change, "Sell excess ammunition and retain one.");
    stack_case(spell, 3, 2, 2, no_change, "Sell spare spells but retain one.");
    stack_case(goods, 50, 50, 0, no_change, "Never remove the final unit of a stack.");
    stack_case(goods, 50, 49, 0, [](auto& f, auto&) { f.entries[4].quantity = 45; }, "Reject changed stacks.");
    stack_case(goods, 50, 49, 0, [](auto& f, auto&) { f.blocked_slot = 4; }, "Protect a quick slot.");
    stack_case(goods, 50, 49, 0, [](auto& f, auto&) { f.unreduced_slot = 4; }, "No credit without a verified reduction.");
    stack_case(goods, 50, 49, 0, [](auto& f, auto&) { put(f.attributes, 0x74, inventory_soul_limit - 489); },
               "Validate the whole stack against the wallet limit before adjusting.");
    stack_case(weapon, 5, 4, 0, no_change, "Reject a forged stack of equipment.");

    CarriedInventory inventory{{{10, weapon, 1, 0}, {20, weapon, 1, 0}, {30, rare_weapon, 1, 0},
                               {40, goods, 50, 0}, {50, goods, 10, 0}, {60, rare_weapon, 1, 0},
                               {70, weapon + 1, 1, 0}}, {}, 50};
    inventory.equipped.fill(-1);
    inventory.equipped.front() = 1;
    const auto groups = group_inventory(inventory, {});
    check(groups.size() == 4 && groups[0].units == 2 && groups[0].equipped == 1 && groups[0].sellable == 0 &&
          groups[1].units == 1 && groups[3].units == 60 && groups[3].sellable == 0,
          "Group exact IDs, sum stack quantities, and disable sale without a verified unit price.");

    const std::array offered{InventoryGroup{weapon, 2, 2, 1, 1, unit_price, weapon_rarity(1500)},
                             InventoryGroup{weapon + 1, 1, 1, 0, 0, unit_price, weapon_rarity(0)},
                             InventoryGroup{rare_weapon, 2, 2, 0, 1, rare_price, weapon_rarity(2200)},
                             InventoryGroup{rare_weapon + 100, 3, 3, 0, 2, rare_price, weapon_rarity(2000)},
                             InventoryGroup{rare_weapon + 200, 2, 2, 0, 1, rare_price, weapon_rarity(3100)},
                             InventoryGroup{goods, 60, 2, 0, 59, goods_price},
                             InventoryGroup{armor, 2, 2, 0, 1, 80},
                             InventoryGroup{ring, 2, 2, 0, 1, 80},
                             InventoryGroup{arrow, 99, 1, 0, 98, 1},
                             InventoryGroup{spell, 3, 1, 0, 2, 100}};
    const auto ordinary = bulk_sale_lines(offered, false, SaleCategory::weapons);
    auto all = bulk_sale_lines(offered, true, SaleCategory::weapons);
    check(ordinary.size() == 1 && sale_totals(ordinary).souls == unit_price,
          "Weapons only skips the two rare routes, unknown weapons and non-equipment by default.");
    check(all.size() == 3 && sale_totals(all).quantity == 4 && sale_totals(all).souls == unit_price + 3 * rare_price,
          "Rare opt-in adds both rare routes and uses the full excess quantity.");
    if (all.size() != 3) return 1;
    for (const auto& [scope, id] : {std::pair{SaleCategory::armor, armor}, {SaleCategory::rings, ring},
                                    {SaleCategory::goods, goods}, {SaleCategory::ammunition, arrow},
                                    {SaleCategory::spells, spell}}) {
        const auto selected = bulk_sale_lines(offered, true, scope);
        check(selected.size() == 1 && selected.front().item.id == id, "Each shortcut selects only its own category.");
    }
    const auto combined = bulk_sale_lines(offered, false);
    check(combined.size() == 6 && sale_totals(combined).quantity == 162 &&
          sale_totals(combined).souls == 1163 && bulk_sale_lines(offered, true).size() == 8,
          "All categories include stacks, rings and armor and respect the rare weapon option.");
    all.pop_back(); // This weapon is not in the test inventory.
    const auto plan = plan_inventory_sale(inventory, all);
    check(plan && plan->size() == 2 && (*plan)[0].sold.handle == 60 && (*plan)[0].retained.handle == 30 &&
          (*plan)[1].sold.handle == 10 && (*plan)[1].retained.handle == 20,
          "Plan all IDs in descending slot order and preserve equipped gear and one exact copy of each.");
    auto over = all;
    over.front().quantity = 2;
    check(!plan_inventory_sale(inventory, over), "Never select the last copy.");
    if (!plan) return 1;
    auto modified = inventory;
    modified.entries[5] = {};
    const auto partial = verify_sold_copies(modified, all, *plan);
    check(partial && partial->quantity == 1 && partial->souls == rare_price, "Price a partial receipt from the exact removed copy.");
    modified.entries[0] = {};
    const auto full = verify_sold_copies(modified, all, *plan);
    check(full && full->quantity == 2 && full->souls == rare_price + unit_price, "Verify mixed receipts against inventory.");
    modified.entries[5] = inventory.entries[5];
    check(!verify_sold_copies(modified, all, *plan), "Reject a receipt that skips an earlier transaction.");
    inventory.equipped.front() = 0;
    inventory.entries[1] = {};
    check(!plan_inventory_sale(inventory, all), "Reject a stale batch after an inventory change.");

    SalePrices prices;
    auto goods_table = table("EQUIP_PARAM_GOODS_ST", goods, goods_price, 0x10);
    auto ammo_table = table("EQUIP_PARAM_WEAPON_ST", arrow, 1, 0x1c);
    auto ring_table = table("EQUIP_PARAM_ACCESSORY_ST", ring, 80, 0x14);
    auto armor_table = table("EQUIP_PARAM_PROTECTOR_ST", armor, 80, 0x1c);
    goods_table[0x60 + 0x45] = 0x18;
    ammo_table[0x60 + 0x104] = 0x80;
    ammo_table[0x60 + 0x105] = 0x02;
    ammo_table[0x60 + 0xe2] = 13;
    put(ammo_table, 0x60 + 0x58, -1);
    ring_table[0x60 + 0x3c] = 0x09;
    armor_table[0x60 + 0xd8] = armor_table[0x60 + 0xdf] = 1;
    check(prices.load_table(3, goods_table) && prices.load_table(0, ammo_table) && prices.load_table(2, ring_table) &&
          prices.load_table(1, armor_table) && prices.lookup(goods).price == goods_price &&
          prices.lookup(arrow).price == 1 && prices.lookup(arrow).rarity == WeaponRarity::ordinary &&
          prices.lookup(arrow + 1).price < 0 &&
          prices.lookup(ring).price == 80 && prices.lookup(armor).price == 80,
          "Map all four parameter tables and never normalize ammo to a neighboring ID.");
    CarriedInventory mixed{{{10, ring, 1, 0}, {20, ring, 1, 0}, {30, goods, 50, 0}, {40, goods, 10, 0},
                            {50, arrow, 99, 0}}, {}, 50};
    mixed.equipped.fill(-1);
    mixed.equipped[0] = 0;
    const auto rows = group_inventory(mixed, prices);
    auto lines = bulk_sale_lines(rows, false);
    check(lines.size() == 3 && sale_totals(lines).quantity == 158 && sale_totals(lines).souls == 768,
          "Aggregate two stacks, one duplicate ring and ammo using the same prices as the sale.");
    const auto mixed_plan = plan_inventory_sale(mixed, lines);
    if (!mixed_plan || mixed_plan->size() != 4) return 1;
    for (int skip : {0, 1, 2}) {
        Fixture f;
        current = &f;
        std::ranges::copy(mixed.entries, f.entries.begin());
        if (skip == 1) f.blocked_slot = 4;
        if (skip == 2) f.unreduced_slot = 4;
        auto p = params(f);
        p.quantity = static_cast<unsigned>(mixed_plan->size());
        p.total_price = sale_totals(lines).souls;
        std::ranges::copy(*mixed_plan, p.copies.begin());
        const auto sold = run(&p);
        auto snapshot = mixed;
        snapshot.entries.assign(f.entries.begin(), f.entries.end());
        const auto receipt = verify_sold_copies(snapshot, lines, *mixed_plan, sold);
        check(!f.wrong_arguments && receipt && receipt->quantity == (skip ? 60 : 158) &&
              receipt->souls == (skip ? 670 : 768) && f.balance() == mixed.souls + receipt->souls &&
              f.entries[0].handle == 10 && !f.entries[1].quantity && f.entries[2].quantity == 1 &&
              !f.entries[3].quantity && f.entries[4].quantity == (skip ? 99 : 1),
              "Mixed sales retain exactly one per ID, skip protected slots and credit actual units.");
        ++snapshot.entries[2].quantity;
        check(!verify_sold_copies(snapshot, lines, *mixed_plan, sold), "Reject a mismatched remaining stack.");
    }
    VirtualFree(code, 0, MEM_RELEASE);

    auto changed = mixed;
    --changed.entries[2].quantity;
    check(!plan_inventory_sale(changed, lines), "Reject a stale stack even if the number of slots stayed the same.");
    changed = mixed;
    changed.entries[3].handle = 30;
    check(!plan_inventory_sale(changed, lines) && group_inventory(changed, prices).back().sellable == 0,
          "Protect ambiguous handles in both the preview and the sale.");
    changed = mixed;
    changed.equipped[1] = 4;
    check(!plan_inventory_sale(changed, lines) && group_inventory(changed, prices).front().sellable == 0,
          "Protect equipped ammunition.");
    lines.push_back(lines.front());
    check(!plan_inventory_sale(mixed, lines), "Reject duplicate request lines for the same ID.");
    for (unsigned flags : {0x08u, 0x10u, 0x1cu}) {
        goods_table[0x60 + 0x45] = static_cast<std::uint8_t>(flags);
        check(prices.load_table(3, goods_table) && prices.lookup(goods).price < 0,
              "Protect unique goods and goods missing either merchant flag.");
    }
    check(!prices.load_table(3, ammo_table) && prices.lookup(goods).price < 0 &&
          !prices.load_table(3, std::span(goods_table).first(0x100)), "Reject mismatched and truncated data.");

    CarriedInventory variants{{{1, weapon, 1, 0}, {2, weapon, 1, 0}, {3, weapon + 100, 1, 0},
                               {4, weapon + 1, 1, 0}, {5, weapon + 100, 1, 0}}, {}, 0};
    variants.equipped.fill(-1);
    const auto split = group_inventory(variants, {});
    check(split.size() == 3 && split[0].units == 2 && split[1].units == 1 && split[2].units == 2,
          "Infusions and reinforcement levels never share a group.");
    auto shield_table = table("EQUIP_PARAM_WEAPON_ST", 16120100, 90, 0x1c);
    shield_table[0x60 + 0xe2] = 12;
    shield_table[0x60 + 0x104] = 0x80;
    shield_table[0x60 + 0x105] = 2;
    check(prices.load_table(0, shield_table), "Read shield data from the weapon table.");
    variants.entries = {{1, 16120103, 1, 0}, {2, 16120103, 1, 0}, {3, 16120003, 1, 0}};
    const auto shields = group_inventory(variants, prices);
    const auto shield_lines = bulk_sale_lines(shields, false, SaleCategory::shields);
    check(shield_lines.size() == 1 && shield_lines.front().item.id == 16120103 &&
          shield_lines.front().quantity == 1 && bulk_sale_lines(shields, true, SaleCategory::weapons).empty(),
          "Keep infused shields separate from weapons, including atypical shield IDs.");

    if (!failures) std::puts("Inventory grouping, sale protection and wallet credit checks passed.");
    return failures ? 1 : 0;
}
