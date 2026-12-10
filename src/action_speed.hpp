#pragma once

#include "process.hpp"

namespace ds3 {

class ActionSpeed {
public:
    static bool verify(const Process& process);
    bool install(const Process& process, std::uintptr_t player, std::uintptr_t behavior,
                 std::uintptr_t physics, float rate);
    void disarm();
    bool clear();
    bool owned() const { return static_cast<bool>(owner_); }
    void abandon_exited();

private:
    struct Control {
        std::uintptr_t world_slot, game_data_slot, game_manager_slot, loading_flags;
        std::uintptr_t player, behavior, physics, continuation;
        float rate;
        std::uintptr_t controller_continuation;
        std::uint64_t animation_steps;
    };

    bool restore_entries(bool installing = false);
    void release();

    Handle owner_;
    std::uintptr_t image_{}, code_{}, controller_code_{}, control_{};
    std::size_t code_size_{};
    DWORD animation_protection_{}, controller_protection_{};
    bool animation_attempted_{}, controller_attempted_{};
};

} // namespace ds3
