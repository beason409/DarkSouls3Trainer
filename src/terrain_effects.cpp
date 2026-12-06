#include "terrain_effects.hpp"
#include "game_params.hpp"

#include <algorithm>
#include <array>
#include <cstring>

namespace ds3 {
namespace {

constexpr ParamLayout floor_materials{33, 50, 0x4f0, 0x60, 0, 49};
constexpr char material_type[] = "HIT_MTRL_PARAM_ST";
using MaterialRow = std::array<std::int32_t, floor_materials.row_size / sizeof(std::int32_t)>;

enum ContactEffect : std::int32_t {
    none = no_contact_effect,
    deep_poison = 4001,
    shallow_poison = 4003,
    toxic_pool = 4010,
    shallow_toxic = 4012,
    ground_fire = 4020,
    weak_slow = 4100,
    strong_slow = 4101,
    wading = 4300,
    prevent_fall_damage = 4080,
};

struct HazardMaterial {
    unsigned id;
    ContactEffect first;
    ContactEffect second;
};

// A material has two contact slots, each with eight ceremony variants.
constexpr std::array<std::array<unsigned, 8>, 2> contact_offsets{{
    {0x04, 0x14, 0x18, 0x1c, 0x20, 0x24, 0x28, 0x2c},
    {0x08, 0x30, 0x34, 0x38, 0x3c, 0x40, 0x44, 0x48},
}};
constexpr HazardMaterial hazard_materials[]{
    {7, ground_fire, none},
    {20, none, wading},
    {21, none, wading},
    {22, weak_slow, wading},
    {23, none, shallow_poison},
    {24, strong_slow, deep_poison},
    {25, weak_slow, deep_poison},
    {26, none, shallow_poison},
    {27, strong_slow, wading},
    {30, none, toxic_pool},
    {37, none, shallow_toxic},
    {38, weak_slow, toxic_pool},
    {39, strong_slow, toxic_pool},
    {41, strong_slow, none},
    {48, deep_poison, prevent_fall_damage},
};

} // namespace

std::uintptr_t terrain_table(const Process& process) {
    return param_table(process, floor_materials.index);
}

std::optional<TerrainLinks> find_terrain_links(const Process& process) {
    constexpr auto rows_end = floor_materials.first_offset + floor_materials.row_count * floor_materials.row_size;
    const auto table = terrain_table(process);
    if (!read_param_rows(process, table, floor_materials)) return std::nullopt;
    const auto type_offset = process.read<std::uint64_t>(table + 0x10).value_or(0);
    std::array<char, sizeof(material_type)> type{};
    if (type_offset < rows_end || type_offset > 0x10000 ||
        !process.read_bytes(table + type_offset, type.data(), type.size()) || std::memcmp(type.data(), material_type, type.size()))
        return std::nullopt;

    std::array<MaterialRow, floor_materials.row_count> rows{};
    const auto row_base = table + floor_materials.first_offset;
    if (!process.read_bytes(row_base, rows.data(), sizeof(rows)) || terrain_table(process) != table)
        return std::nullopt;

    TerrainLinks result{table, {}};
    for (const auto& material : hazard_materials) {
        const auto address = row_base + material.id * floor_materials.row_size;
        const std::array effects{material.first, material.second};
        for (std::size_t slot = 0; slot < effects.size(); ++slot) {
            const auto effect = effects[slot];
            for (const auto offset : contact_offsets[slot]) {
                if (rows[material.id][offset / sizeof(std::int32_t)] != effect) return std::nullopt;
                if (effect != none && effect != prevent_fall_damage) result.hazards.push_back({address + offset, effect});
            }
        }
    }
    return result;
}

} // namespace ds3
