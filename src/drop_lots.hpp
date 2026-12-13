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
    std::vector<std::uint8_t> applied_rows;
};

enum class DropLotState { applied, original, replaced, changed, unavailable };

std::uintptr_t drop_lot_table(const Process& process);
std::optional<DropLots> find_drop_lots(const Process& process);
DropLotState inspect_drop_lots(const Process& process, const DropLots& previous);

}
