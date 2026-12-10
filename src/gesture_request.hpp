#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace ds3 {

inline constexpr std::size_t gesture_count = 33;
inline constexpr std::uint32_t gesture_achievement_event = 6099;

struct GestureRequest {
    std::uintptr_t world_slot, game_data_slot, game_manager_slot, loading_flags;
    std::uintptr_t player, attributes, gesture_data, gesture_vtable, unlock, native_map;
    std::uint32_t id, native_id;
    std::uintptr_t popup_slot, expected_popup, show_popup;
    std::uintptr_t flags_slot, expected_flags, flag_read, flag_write;
    std::uint32_t popup_id, flag;
    std::array<std::uint32_t, gesture_count> sync_flags;
    std::uint32_t popup_mode;
};

struct GestureReward {
    std::uint32_t id, native_id, popup_id, flag;
};

struct GestureDispatchControl {
    std::uint32_t phase, result;
    GestureRequest request;
    std::uint32_t count, popup_index;
    std::array<GestureReward, gesture_count> rewards;
    std::array<std::uint8_t, gesture_count> outcomes;
    bool notice_timer_started;
    std::uint32_t last_notice_ms;
    std::uintptr_t notice_clock;
};

static_assert(offsetof(GestureRequest, id) == 0x50 && offsetof(GestureRequest, popup_slot) == 0x58 &&
              offsetof(GestureRequest, flags_slot) == 0x70 && offsetof(GestureRequest, popup_id) == 0x90 &&
              offsetof(GestureRequest, sync_flags) == 0x98 && offsetof(GestureRequest, popup_mode) == 0x11c &&
              sizeof(GestureRequest) == 0x120);
static_assert(offsetof(GestureDispatchControl, request) == 8 && offsetof(GestureDispatchControl, count) == 0x128 &&
              offsetof(GestureDispatchControl, popup_index) == 0x12c && offsetof(GestureDispatchControl, rewards) == 0x130 &&
              offsetof(GestureDispatchControl, outcomes) == 0x340 &&
              offsetof(GestureDispatchControl, notice_timer_started) == 0x361 &&
              offsetof(GestureDispatchControl, last_notice_ms) == 0x364 &&
              offsetof(GestureDispatchControl, notice_clock) == 0x368);

} // namespace ds3
