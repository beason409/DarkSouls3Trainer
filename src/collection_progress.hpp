#pragma once

#include "localization.hpp"

#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace ds3 {

class Process;

enum class Collection : std::size_t { rings, sorceries, pyromancies, miracles, gestures, infusions, count };
inline constexpr std::size_t collection_count = static_cast<std::size_t>(Collection::count);
constexpr std::size_t collection_index(Collection collection) { return static_cast<std::size_t>(collection); }

struct CollectionEntry {
    std::uint32_t id;
    Phrase name;
};

struct CollectionDefinition {
    const char* key;
    Phrase title;
    std::span<const CollectionEntry> entries;
};

extern const std::array<CollectionDefinition, collection_count> collections;

using CollectionEntries = std::bitset<107>;
struct CollectionProgress {
    // A missing field indicates that its source could not be read consistently.
    std::array<std::optional<CollectionEntries>, collection_count> obtained{};
    std::optional<std::uint64_t> character_generation;

    bool operator==(const CollectionProgress&) const = default;
};

std::optional<CollectionProgress> read_collection_progress(const Process& process, std::uintptr_t attributes);

} // namespace ds3
