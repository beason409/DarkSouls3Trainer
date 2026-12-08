#include "hit_protection.hpp"
#include "code_patch.hpp"
#include "profile.hpp"

#include <cstddef>

namespace ds3 {
namespace {

using namespace code_patch;

// Steam 1.15.2. This dispatcher has already identified the source type.
constexpr std::uintptr_t dispatch = 0x83864d;
constexpr std::uintptr_t source_unknown = 0x83872b;
constexpr std::uintptr_t source_character = 0x838716;
constexpr std::uintptr_t reject_hit = 0x838738;
constexpr std::uintptr_t projectile_owner_read = 0x96fa16;
constexpr std::array<std::uint8_t, 18> original{
    0x8b, 0xd0, 0x85, 0xc0, 0x0f, 0x84, 0xd4, 0x00, 0x00, 0x00,
    0xff, 0xca, 0x0f, 0x84, 0xb7, 0x00, 0x00, 0x00,
};
constexpr std::array<std::uint8_t, 13> rejected{
    0x32, 0xc0, 0x48, 0x8b, 0x5c, 0x24, 0x40, 0x48, 0x83, 0xc4, 0x20, 0x5e, 0xc3,
};
constexpr std::array<std::uint8_t, 7> owner_read{0x41, 0x8b, 0x8e, 0xec, 0x04, 0x00, 0x00};

extern "C" {
extern const std::uint8_t Ds3HitProtectionStart[], Ds3HitProtectionControl[], Ds3HitProtectionEnd[];
}

struct HitControl {
    std::uintptr_t world_slot;
    std::uintptr_t data_slot;
    std::uintptr_t game_manager_slot;
    std::uintptr_t player;
    std::uintptr_t continuation;
    std::uintptr_t unknown;
    std::uintptr_t character;
    std::uintptr_t rejected;
    std::uint64_t tag;

    bool operator==(const HitControl&) const = default;
};

static_assert(sizeof(std::uintptr_t) == 8);
static_assert(offsetof(HitControl, data_slot) == 0x08 && offsetof(HitControl, game_manager_slot) == 0x10);
static_assert(offsetof(HitControl, player) == 0x18 && offsetof(HitControl, continuation) == 0x20);
static_assert(offsetof(HitControl, unknown) == 0x28 && offsetof(HitControl, character) == 0x30 &&
              offsetof(HitControl, rejected) == 0x38);

HitControl hit_control(std::uintptr_t image, std::uintptr_t player) {
    return {image + profile::world_char, image + profile::game_data, image + profile::game_manager, player,
            image + dispatch + original.size(), image + source_unknown, image + source_character,
            image + reject_hit, 0x4453334849540001};
}

bool ready(const Process& process, const HitControl& control) {
    const auto world = process.ptr(control.world_slot);
    if (!world || !control.player || process.ptr(world + 0x80) != control.player) return false;
    const auto settings = process.ptr(process.ptr(control.data_slot) + 0x58);
    const auto manager = process.ptr(control.game_manager_slot);
    const auto modules = process.ptr(control.player + 0x1f90);
    return settings && manager && modules && process.read<std::uint8_t>(settings + 0x20) == 1 &&
           process.read<std::uint8_t>(manager + 0xb1c) == 0 &&
           process.read<int>(process.ptr(modules + 0x18) + 0xd8).value_or(0) > 0;
}

bool matches(const Process& process, std::uintptr_t rva, auto expected) {
    decltype(expected) bytes{};
    return process.read_bytes(process.base() + rva, bytes.data(), bytes.size()) && bytes == expected;
}

} // namespace

bool HitProtection::verify(const Process& process) {
    return process.base() && matches(process, dispatch, original) && matches(process, reject_hit, rejected) &&
           matches(process, projectile_owner_read, owner_read);
}

bool HitProtection::install(const Process& process, std::uintptr_t player) {
    if (owned() || !process.writer() || !process.alive() || !verify(process)) return false;
    const auto control = hit_control(process.base(), player);
    if (!ready(process, control)) return false;

    std::array<std::uint8_t, 512> stub{};
    const auto start = reinterpret_cast<std::uintptr_t>(Ds3HitProtectionStart);
    const auto size = reinterpret_cast<std::uintptr_t>(Ds3HitProtectionEnd) - start;
    const auto control_offset = reinterpret_cast<std::uintptr_t>(Ds3HitProtectionControl) - start;
    if (size > stub.size() || control_offset > size || size - control_offset != sizeof(std::uintptr_t))
        return false;

    HANDLE duplicate{};
    const auto self = GetCurrentProcess();
    if (!DuplicateHandle(self, process.writer(), self, &duplicate, 0, FALSE, DUPLICATE_SAME_ACCESS)) return false;
    owner_.reset(duplicate);
    image_ = process.base();
    player_ = player;
    const auto entry = image_ + dispatch;
    control_ = reinterpret_cast<std::uintptr_t>(
        VirtualAllocEx(duplicate, nullptr, sizeof(control), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    if (!control_) {
        release();
        return false;
    }
    std::memcpy(stub.data(), Ds3HitProtectionStart, size);
    std::memcpy(stub.data() + control_offset, &control_, sizeof(control_));
    code_size_ = size;
    code_ = reinterpret_cast<std::uintptr_t>(
        VirtualAllocEx(duplicate, nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    DWORD previous{};
    if (!code_ || !remote_write(duplicate, control_, &control, sizeof(control)) ||
        !remote_write(duplicate, code_, stub.data(), size) ||
        !VirtualProtectEx(duplicate, reinterpret_cast<void*>(code_), size, PAGE_EXECUTE_READ, &previous) ||
        !FlushInstructionCache(duplicate, reinterpret_cast<void*>(code_), size)) {
        release();
        return false;
    }

    SuspendedThreads stopped;
    if (!stopped.capture(GetProcessId(duplicate)) || !stopped.outside(entry, original.size()) ||
        !verify(process) || !ready(process, control)) {
        release();
        return false;
    }
    entry_write_attempted_ = true;
    if (write_code(duplicate, entry, absolute_jump<original.size()>(code_), original_protection_)) return true;
    if (write_code(duplicate, entry, original, original_protection_)) release();
    else disarm();
    return false;
}

void HitProtection::disarm() {
    HitControl current{};
    const auto process = owner_.get();
    if (own_allocation(process, control_) && remote_read(process, control_, &current, sizeof(current)) &&
        current == hit_control(image_, player_)) {
        constexpr std::uintptr_t disabled = 0;
        remote_write(process, control_ + offsetof(HitControl, player), &disabled, sizeof(disabled));
    }
}

bool HitProtection::clear() {
    if (!owned()) return true;
    if (WaitForSingleObject(owner_.get(), 0) == WAIT_OBJECT_0 || !entry_write_attempted_) {
        release();
        return true;
    }
    disarm();
    const auto entry = image_ + dispatch;
    const auto process = owner_.get();
    SuspendedThreads stopped;
    if (!stopped.capture(GetProcessId(process)) || !stopped.outside(entry, original.size(), code_, code_size_))
        return false;
    if (!has_bytes(process, entry, original) && !has_bytes(process, entry, absolute_jump<original.size()>(code_)))
        return false;
    if (!write_code(process, entry, original, original_protection_)) return false;
    release();
    return true;
}

void HitProtection::abandon_exited() {
    if (owned() && WaitForSingleObject(owner_.get(), 0) == WAIT_OBJECT_0) release();
}

void HitProtection::release() {
    const auto process = owner_.get();
    if (code_ && own_allocation(process, code_))
        VirtualFreeEx(process, reinterpret_cast<void*>(code_), 0, MEM_RELEASE);
    if (control_ && own_allocation(process, control_))
        VirtualFreeEx(process, reinterpret_cast<void*>(control_), 0, MEM_RELEASE);
    owner_.reset();
    image_ = player_ = code_ = control_ = 0;
    code_size_ = original_protection_ = 0;
    entry_write_attempted_ = false;
}

} // namespace ds3
