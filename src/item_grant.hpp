#pragma once

#include "app.hpp"

#include <optional>

namespace ds3 {

class Process;

struct InventoryCount {
    std::uintptr_t attributes{};
    std::uintptr_t carried_context{};
    std::uintptr_t storage_context{};
    int carried{};
    int stored{};
    std::uintptr_t manager{};
    std::uint32_t item_id{};
};

struct InventoryDelta {
    int carried{};
    int stored{};
};

struct GrantActor {
    std::uintptr_t image{};
    std::uintptr_t player{};
    std::uintptr_t attributes{};
};

std::optional<InventoryCount> read_inventory_count(const Process& process, std::uintptr_t attributes,
                                                   std::uint32_t item_id);
std::optional<std::vector<std::uint32_t>> read_collection_inventory(const Process& process,
                                                                    std::uintptr_t attributes);
bool same_inventory_context(const InventoryCount& before, const InventoryCount& after);
std::optional<InventoryDelta> verify_inventory_delta(const InventoryCount& before, const InventoryCount& after,
                                                      int requested);

// The caller supplies the current verified, offline process and 1.15.2 addresses.
bool inventory_operation_in_flight(unsigned long pid);
Result grant_inventory(HANDLE process, std::uintptr_t map_item_global,
                       std::uintptr_t inventory_function, std::uintptr_t addable_quantity_function,
                       GrantActor actor, std::uint32_t id, int quantity, bool& may_have_changed);

}
