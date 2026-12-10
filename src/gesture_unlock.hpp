#pragma once

#include "gesture_request.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <span>

namespace ds3 {

class Process;
struct InventoryOwner;

inline constexpr std::uintptr_t gesture_data_vtable = 0x27c4070;
inline constexpr std::uintptr_t gesture_unlock_function = 0x59f270;
inline constexpr std::uintptr_t gesture_native_map = 0x45672e0;

struct GestureRecords {
    std::uintptr_t data;
    std::array<std::uint32_t, 41> packed;

    std::optional<bool> unlocked(std::uint32_t id) const;
};

enum class GestureUnlockResult { unlocked, already_unlocked, invalid, failed, pending, flag_pending, busy };

struct GestureBatchResult {
    GestureUnlockResult result;
    std::uint32_t unlocked{}, already{}, flags_pending{};
};

std::optional<GestureRecords> read_gesture_records(const Process& process, std::uintptr_t attributes);
std::optional<bool> read_unlocked_gesture(const Process& process, std::uintptr_t attributes, std::uint32_t id);
std::optional<std::uint32_t> read_native_gesture_id(const Process& process, std::uint32_t id);
bool verify_gesture_unlock(const Process& process);
bool verify_gesture_reward(const Process& process);
GestureUnlockResult unlock_gesture(const Process& process, const InventoryOwner& owner, std::uint32_t id);
GestureBatchResult unlock_gestures(const Process& process, const InventoryOwner& owner, std::span<const std::uint32_t> ids);
GestureUnlockResult sync_completed_gesture_flags(const Process& process, const InventoryOwner& owner);
std::optional<bool> read_gesture_flag_sync(const Process& process, const InventoryOwner& owner);
std::optional<bool> read_gesture_reward_flags(const Process& process, const InventoryOwner& owner,
                                              std::span<const std::uint32_t> ids);
bool maintain_gesture_dispatch(unsigned long pid, bool cancel = false);

std::optional<GestureRequest> make_gesture_request(const Process& process, const InventoryOwner& owner,
                                                  const GestureRecords& records, std::uint32_t id);
std::optional<GestureReward> read_gesture_reward(const Process& process, std::uint32_t id);

} // namespace ds3
