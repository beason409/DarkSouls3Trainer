#include "action_speed.hpp"
#include "code_patch.hpp"
#include "profile.hpp"

#include <cstddef>

namespace ds3 {
namespace {

using namespace code_patch;

constexpr std::uintptr_t read_rate = 0x9a3dc5;
constexpr std::array<std::uint8_t, 16> original{
    0xf3, 0x0f, 0x10, 0x83, 0x58, 0x0a, 0x00, 0x00, // movss xmm0,[rbx+0xa58]
    0xf3, 0x0f, 0x59, 0x83, 0x60, 0x09, 0x00, 0x00, // mulss xmm0,[rbx+0x960]
};
constexpr std::array<std::uint8_t, 32> animation_continuation{
    0xf3, 0x0f, 0x59, 0xd0, 0x80, 0xbb, 0x61, 0x0a, 0x00, 0x00, 0x00,
    0x74, 0x03, 0x0f, 0x28, 0xd6, 0x80, 0xbb, 0x67, 0x0a, 0x00, 0x00, 0x00, 0x74, 0x37,
    0x48, 0x8d, 0x8b, 0x30, 0x09, 0x00, 0x00,
};
constexpr std::uintptr_t build_character_step = 0x34c580;
constexpr std::array<std::uint8_t, 5> scale_step{0xf3, 0x0f, 0x59, 0x51, 0x08};
// The controller pre-step consumes the character delta instead of the scene
// delta when enabled. The same pre-step forwards it to the platform physics.
constexpr std::uintptr_t read_controller_step = 0x106df9f;
constexpr std::array<std::uint8_t, 21> original_controller{
    0x38, 0x99, 0xdc, 0x00, 0x00, 0x00, 0x74, 0x0a, 0xf3, 0x0f, 0x10,
    0x89, 0xd8, 0x00, 0x00, 0x00, 0xeb, 0x03, 0x0f, 0x28, 0xce,
};
constexpr std::array<std::uint8_t, 6> controller_dispatch{0x48, 0x8b, 0xcf, 0xff, 0x50, 0x30};

extern "C" {
extern const std::uint8_t Ds3ActionSpeedStart[], Ds3ActionSpeedControl[], Ds3ActionSpeedEnd[];
extern const std::uint8_t Ds3ActionSpeedControllerStart[];
}

bool matches(const Process& process, std::uintptr_t rva, auto expected) {
    decltype(expected) bytes{};
    return process.read_bytes(process.base() + rva, bytes.data(), bytes.size()) && bytes == expected;
}

bool restore_entry(HANDLE process, bool attempted, bool installing, std::uintptr_t entry, const auto& bytes,
                   const auto& jump, DWORD& protection) {
    return !attempted || ((installing || has_bytes(process, entry, bytes) || has_bytes(process, entry, jump)) &&
                          write_code(process, entry, bytes, protection));
}

} // namespace

bool ActionSpeed::verify(const Process& process) {
    return process.base() && matches(process, read_rate, original) &&
           matches(process, read_rate + original.size(), animation_continuation) &&
           matches(process, build_character_step, scale_step) &&
           matches(process, read_controller_step, original_controller) &&
           matches(process, read_controller_step + original_controller.size(), controller_dispatch);
}

bool ActionSpeed::install(const Process& process, std::uintptr_t player, std::uintptr_t behavior,
                          std::uintptr_t physics, float rate) {
    static_assert(offsetof(Control, world_slot) == 0 && offsetof(Control, game_data_slot) == 0x08 &&
                  offsetof(Control, game_manager_slot) == 0x10 && offsetof(Control, loading_flags) == 0x18 &&
                  offsetof(Control, player) == 0x20 && offsetof(Control, behavior) == 0x28 &&
                  offsetof(Control, physics) == 0x30 && offsetof(Control, continuation) == 0x38 &&
                  offsetof(Control, rate) == 0x40 && offsetof(Control, controller_continuation) == 0x48 &&
                  offsetof(Control, animation_steps) == 0x50);
    if (owned() || !process.writer() || !player || !behavior || !physics ||
        !(rate >= 0.1f && rate <= 10.0f) || !verify(process)) return false;

    const auto entry = process.base() + read_rate;
    const auto controller_entry = process.base() + read_controller_step;
    const Control config{process.base() + profile::world_char, process.base() + profile::game_data,
                         process.base() + profile::game_manager, process.base() + profile::loading_flags,
                         player, behavior, physics, entry + original.size(), 0.0f,
                         controller_entry + original_controller.size(), 0};
    const auto ready = [&] {
        const auto world = process.ptr(config.world_slot);
        const auto settings = process.ptr(process.ptr(config.game_data_slot) + 0x58);
        const auto manager = process.ptr(config.game_manager_slot);
        const auto modules = process.ptr(player + 0x1f90);
        return world && settings && manager && modules && process.ptr(world + 0x80) == player &&
               process.ptr(behavior + 8) == player && process.ptr(modules + 0x28) == behavior &&
               process.ptr(modules + 0x68) == physics &&
               process.read<std::uint8_t>(settings + 0x20) == 1 &&
               process.read<std::uint8_t>(manager + 0xb1c) == 0 &&
               process.read<std::uint32_t>(config.loading_flags) == 0;
    };
    if (!ready()) return false;

    std::array<std::uint8_t, 768> stub{};
    const auto start = reinterpret_cast<std::uintptr_t>(Ds3ActionSpeedStart);
    const auto size = reinterpret_cast<std::uintptr_t>(Ds3ActionSpeedEnd) - start;
    const auto control_offset = reinterpret_cast<std::uintptr_t>(Ds3ActionSpeedControl) - start;
    const auto controller_offset = reinterpret_cast<std::uintptr_t>(Ds3ActionSpeedControllerStart) - start;
    if (size > stub.size() || !controller_offset || controller_offset >= control_offset ||
        control_offset > size || size - control_offset != sizeof(std::uintptr_t))
        return false;

    HANDLE duplicate{};
    const auto self = GetCurrentProcess();
    if (!DuplicateHandle(self, process.writer(), self, &duplicate, 0, FALSE, DUPLICATE_SAME_ACCESS)) return false;
    owner_.reset(duplicate);
    image_ = process.base();
    code_size_ = size;
    control_ = reinterpret_cast<std::uintptr_t>(
        VirtualAllocEx(duplicate, nullptr, sizeof(config), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    if (!control_) {
        release();
        return false;
    }
    std::memcpy(stub.data(), Ds3ActionSpeedStart, size);
    std::memcpy(stub.data() + control_offset, &control_, sizeof(control_));
    code_ = reinterpret_cast<std::uintptr_t>(
        VirtualAllocEx(duplicate, nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    controller_code_ = code_ + controller_offset;
    DWORD previous{};
    if (!code_ || !remote_write(duplicate, control_, &config, sizeof(config)) ||
        !remote_write(duplicate, code_, stub.data(), size) ||
        !VirtualProtectEx(duplicate, reinterpret_cast<void*>(code_), size, PAGE_EXECUTE_READ, &previous) ||
        !FlushInstructionCache(duplicate, reinterpret_cast<void*>(code_), size)) {
        release();
        return false;
    }

    SuspendedThreads stopped;
    if (!stopped.capture(GetProcessId(duplicate)) ||
        !stopped.outside(entry, original.size(), controller_entry, original_controller.size()) ||
        !verify(process) || !ready()) {
        release();
        return false;
    }
    controller_attempted_ = true;
    if (write_code(duplicate, controller_entry, absolute_jump<original_controller.size()>(controller_code_), controller_protection_)) {
        animation_attempted_ = true;
        if (write_code(duplicate, entry, absolute_jump<original.size()>(code_), animation_protection_)) {
            const auto rate_address = control_ + offsetof(Control, rate);
            float applied{};
            if (remote_write(duplicate, rate_address, &rate, sizeof(rate)) &&
                remote_read(duplicate, rate_address, &applied, sizeof(applied)) && applied == rate)
                return true;
        }
    }
    disarm();
    if (restore_entries(true)) release();
    return false;
}

void ActionSpeed::disarm() {
    const auto process = owner_.get();
    if (!owned() || !own_allocation(process, control_)) return;
    Control config{};
    if (remote_read(process, control_, &config, sizeof(config)) &&
        config.continuation == image_ + read_rate + original.size() &&
        config.controller_continuation == image_ + read_controller_step + original_controller.size() && config.rate != 0.0f) {
        constexpr float disabled = 0.0f;
        remote_write(process, control_ + offsetof(Control, rate), &disabled, sizeof(disabled));
    }
}

bool ActionSpeed::restore_entries(bool installing) {
    const auto process = owner_.get();
    const bool animation = restore_entry(process, animation_attempted_, installing, image_ + read_rate, original,
                                         absolute_jump<original.size()>(code_), animation_protection_);
    const bool controller = restore_entry(process, controller_attempted_, installing, image_ + read_controller_step, original_controller,
                                          absolute_jump<original_controller.size()>(controller_code_), controller_protection_);
    if (animation) animation_attempted_ = false;
    if (controller) controller_attempted_ = false;
    return animation && controller;
}

bool ActionSpeed::clear() {
    if (!owned()) return true;
    if (WaitForSingleObject(owner_.get(), 0) == WAIT_OBJECT_0 || (!animation_attempted_ && !controller_attempted_)) {
        release();
        return true;
    }
    disarm();
    const auto process = owner_.get();
    SuspendedThreads stopped;
    if (!stopped.capture(GetProcessId(process)) ||
        !stopped.outside(image_ + read_rate, original.size(), image_ + read_controller_step, original_controller.size()) ||
        !stopped.outside(code_, code_size_))
        return false;
    if (!restore_entries()) return false;
    release();
    return true;
}

void ActionSpeed::abandon_exited() {
    if (owned() && WaitForSingleObject(owner_.get(), 0) == WAIT_OBJECT_0) release();
}

void ActionSpeed::release() {
    const auto process = owner_.get();
    if (code_ && own_allocation(process, code_))
        VirtualFreeEx(process, reinterpret_cast<void*>(code_), 0, MEM_RELEASE);
    if (control_ && own_allocation(process, control_))
        VirtualFreeEx(process, reinterpret_cast<void*>(control_), 0, MEM_RELEASE);
    owner_.reset();
    image_ = code_ = controller_code_ = control_ = 0;
    code_size_ = animation_protection_ = controller_protection_ = 0;
    animation_attempted_ = controller_attempted_ = false;
}

} // namespace ds3
