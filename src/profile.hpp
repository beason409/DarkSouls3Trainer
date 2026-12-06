#pragma once

#include <array>
#include <cstdint>

namespace ds3::profile {

// Steam app 374320, build 10167187, PE file version 1.15.2.0.
inline constexpr std::array<std::uint8_t, 32> image_sha256{
    0xef, 0x5e, 0x07, 0xc5, 0x52, 0x22, 0xf1, 0x4f, 0xfd, 0xde, 0xcf, 0x2c, 0x72, 0x4a, 0x0c, 0x2a,
    0x95, 0xce, 0xf0, 0xd4, 0xda, 0x0e, 0x07, 0x5b, 0x0d, 0xe0, 0xbb, 0x10, 0x8b, 0x69, 0x49, 0x8c};

inline constexpr std::uintptr_t world_char = 0x477fdb8;
inline constexpr std::uintptr_t game_data = 0x47572b8;
inline constexpr std::uintptr_t game_manager = 0x475ac00;
inline constexpr std::uintptr_t field_area = 0x475abd0;
inline constexpr std::uintptr_t debug_flags = 0x477fe94;
inline constexpr unsigned debug_no_enemy_attack = 0x0b;
inline constexpr unsigned debug_no_enemy_move = 0x0c;
inline constexpr unsigned debug_stop_enemy_ai = 0x0d;
inline constexpr std::uintptr_t animation_transient_default = 0x9a3e78;
inline constexpr std::uintptr_t animation_rate_read = 0x9a3dc5;
inline constexpr std::uint64_t animation_rate_instruction = 0x00000a5883100ff3;
inline constexpr unsigned animation_rate_offset = 0xa58;
inline constexpr std::uintptr_t map_item = 0x4769240;
inline constexpr std::uintptr_t give_item = 0x7c4080;
inline constexpr std::uintptr_t addable_quantity = 0xb047a0;

struct Patch {
    std::uintptr_t offset;
    std::uint64_t original;
    std::uint64_t modified;
    unsigned size;
};

// Byte sequences are stored little-endian.
inline constexpr Patch weight{0x583a5d, 0xf0580ff3, 0x90f6570f, 4};
inline constexpr Patch durability{0x58bfe4, 0xd38b, 0xd231, 2};
// Pass false to the native death finalizer to skip recording and clearing the wallet.
inline constexpr Patch souls_keep{0x48652b, 0x01b041, 0x00b041, 3};
inline constexpr std::uintptr_t drop_weight_getter = 0xe31179;
inline constexpr std::uint64_t drop_weight_original = 0x0f414041b70f45;

}
