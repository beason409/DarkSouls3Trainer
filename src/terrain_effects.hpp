#pragma once

#include <cstdint>
#include <optional>
#include <vector>

namespace ds3 {

class Process;

struct TerrainLink {
    std::uintptr_t address;
    std::int32_t effect;
};

struct TerrainLinks {
    std::uintptr_t table;
    std::vector<TerrainLink> hazards;
};

inline constexpr std::int32_t no_contact_effect = -1;

std::uintptr_t terrain_table(const Process& process);
std::optional<TerrainLinks> find_terrain_links(const Process& process);

} // namespace ds3
