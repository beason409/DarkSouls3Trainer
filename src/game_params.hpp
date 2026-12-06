#pragma once

#include "process.hpp"

#include <cstddef>
#include <vector>

namespace ds3 {

inline constexpr std::uintptr_t solo_param_repository = 0x4798108;

struct ParamLayout {
    unsigned index;
    std::uint16_t row_count;
    unsigned first_offset;
    unsigned row_size;
    std::int32_t first_id;
    std::int32_t last_id;
};

struct ParamRowHeader {
    std::int32_t id;
    std::uint32_t reserved;
    std::uint64_t offset;
    std::uint64_t name_offset;
};
static_assert(sizeof(ParamRowHeader) == 0x18 && offsetof(ParamRowHeader, offset) == 8);

inline std::uintptr_t param_table(const Process& process, unsigned index) {
    if (!process.base()) return 0;
    const auto repository = process.ptr(process.base() + solo_param_repository);
    if (!repository) return 0;
    const auto resource = process.ptr(repository + index * 0x48 + 0x70);
    if (!resource) return 0;
    const auto internal = process.ptr(resource + 0x68);
    return internal ? process.ptr(internal + 0x68) : 0;
}

inline std::optional<std::vector<ParamRowHeader>> read_param_rows(const Process& process,
                                                                 std::uintptr_t table,
                                                                 const ParamLayout& layout) {
    if (!table || !layout.row_count || process.read<std::uint16_t>(table + 0x0a) != layout.row_count ||
        process.read<std::uint8_t>(table + 0x2d) != 0x85) return std::nullopt;

    std::vector<ParamRowHeader> rows(layout.row_count);
    if (!process.read_bytes(table + 0x40, rows.data(), rows.size() * sizeof(ParamRowHeader)) ||
        rows.front().id != layout.first_id || rows.back().id != layout.last_id)
        return std::nullopt;

    std::int32_t previous_id = -1;
    auto expected_offset = layout.first_offset;
    for (const auto& row : rows) {
        if (row.id <= previous_id || row.offset != expected_offset) return std::nullopt;
        previous_id = row.id;
        expected_offset += layout.row_size;
    }
    return rows;
}

} // namespace ds3
