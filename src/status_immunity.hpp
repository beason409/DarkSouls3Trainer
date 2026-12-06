#pragma once

#include "process.hpp"

#include <array>

namespace ds3 {

inline constexpr std::uintptr_t status_immunity_rva = 0xA01470;
inline constexpr std::uint32_t poison_immunity = (1u << 0) | (1u << 1);
inline constexpr std::uint32_t bleed_immunity = 1u << 2;
inline constexpr std::uint32_t curse_immunity = 1u << 3;
inline constexpr std::uint32_t frost_immunity = 1u << 4;
inline constexpr std::uint32_t all_status_immunities = poison_immunity | bleed_immunity | curse_immunity | frost_immunity;

class StatusImmunity {
public:
    static bool verify(const Process& process);
    bool set(const Process& process, std::uintptr_t expected_player, std::uint32_t mask);
    bool clear(const Process& process);
    bool owned() const { return static_cast<bool>(owner_); }
    void abandon_exited();

private:
    void release();

    Handle owner_;
    std::uintptr_t entry_{};
    std::uintptr_t code_{};
    std::uintptr_t parameters_{};
    std::uintptr_t player_{};
    std::uintptr_t manager_{};
    std::size_t code_size_{};
    bool entry_write_attempted_{};
    bool publication_verified_{};
    DWORD original_protection_{};
    std::array<std::uint8_t, 16> published_{};
};

}
