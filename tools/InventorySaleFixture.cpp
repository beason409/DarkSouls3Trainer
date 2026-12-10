#include "inventory_sale.hpp"

#include <cstddef>
#include <cstdio>
#include <cstring>
#include <windows.h>

extern "C" const std::uint8_t Ds3InventorySaleStart[], Ds3InventorySaleEnd[];

namespace {

using namespace ds3;
constexpr std::uint32_t weapon = 0x00109208;
constexpr std::uint32_t rare_weapon = 0x005f5e12;
constexpr std::uint32_t goods = 0x400001f4;
constexpr std::uint32_t arrow = 0x00061a80;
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
    std::array<SaleCopy, 2> copies;
};
static_assert(offsetof(Parameters, copies) == 0x68);

template<class T> std::uintptr_t address(const T* p) {
    return reinterpret_cast<std::uintptr_t>(p);
}

template<class T> void put(auto& memory, std::size_t offset, T value) {
    std::memcpy(memory.data() + offset, &value, sizeof(value));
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
    unsigned blocked_slot = 0;
    unsigned unreduced_slot = 0;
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
    return -1;
}

bool allowed(unsigned category, std::uint32_t id) {
    return category == 0 && (id == weapon || id == rare_weapon);
}

int slot_status(std::uintptr_t equipment, unsigned slot, int kind) {
    if (equipment != address(current->attributes.data()) + equipment_data_offset || kind) current->wrong_arguments = true;
    return slot == current->blocked_slot ? 1 : 0;
}

int adjust(std::uintptr_t equipment, unsigned slot, int amount, int other, bool storage, bool notify) {
    if (equipment != address(current->attributes.data()) + equipment_data_offset ||
        amount != -1 || other || storage || !notify) current->wrong_arguments = true;
    if (slot == current->unreduced_slot) return 0;
    current->entries[slot] = {};
    return -1;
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
    exercise([](auto&, auto& p) { p.copies[0].item_id = goods; }, 0, 0, "Reject consumable goods.");
    exercise([](auto&, auto& p) { p.copies[0].item_id = arrow; }, 0, 0, "Reject stackable ammunition.");
    exercise([](auto&, auto& p) { ++p.copies[0].unit_price; }, 0, 0, "Stop if the native price changed.");
    exercise([](auto& f, auto&) { f.manager[0xb1c] = 1; }, 0, 0, "Stop if the original offline session changed.");
    exercise([](auto& f, auto&) { put(f.world, 0x80, std::uintptr_t{}); }, 0, 0, "Stop if the character changed.");
    exercise([](auto& f, auto&) { put(f.attributes, 0x74, inventory_soul_limit - rare_price); }, 0, 0,
             "Check the total against the wallet limit before removing even the first copy.");
    VirtualFree(code, 0, MEM_RELEASE);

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
                             InventoryGroup{goods, 60, 2, 0, 1, 20}};
    const auto ordinary = bulk_sale_lines(offered, false);
    auto all = bulk_sale_lines(offered, true);
    check(ordinary.size() == 1 && sale_totals(ordinary).souls == unit_price,
          "Default selection skips the two rare routes, unknown weapons and non-equipment.");
    check(all.size() == 3 && sale_totals(all).quantity == 4 && sale_totals(all).souls == unit_price + 3 * rare_price,
          "Rare opt-in adds both rare routes and uses the full excess quantity.");
    if (all.size() != 3) return 1;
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

    if (!failures) std::puts("Inventory grouping, sale protection and wallet credit checks passed.");
    return failures ? 1 : 0;
}
