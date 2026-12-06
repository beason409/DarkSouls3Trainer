#pragma once

#include <cstdint>
#include <optional>
#include <vector>

namespace ds3 {

class Process;

struct DropLotWeight {
    std::uintptr_t address;
    std::uint16_t weight;
};

struct DropLots {
    std::uintptr_t table;
    std::vector<DropLotWeight> empty_weights;
};

std::uintptr_t drop_lot_table(const Process& process);
std::optional<DropLots> find_drop_lots(const Process& process);

}
