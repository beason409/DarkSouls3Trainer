#include "status_immunity.hpp"
#include "profile.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstring>
#include <ranges>
#include <tlhelp32.h>
#include <vector>

namespace ds3 {
namespace {

constexpr std::array<std::uint8_t, 16> original_entry{
    0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0x59, 0x08, 0x8B, 0xFA,
};
constexpr std::uint32_t control_tag = 0x334D4D49;
constexpr unsigned effects_offset = 0x11C8;

struct StatusControl {
    std::uintptr_t world_slot;
    std::uintptr_t data_slot;
    std::uintptr_t game_manager_slot;
    std::uintptr_t player;
    std::uintptr_t effects;
    std::uint32_t mask;
    std::uint32_t tag;
};

static_assert(sizeof(std::uintptr_t) == 8);
static_assert(offsetof(StatusControl, data_slot) == 0x08);
static_assert(offsetof(StatusControl, game_manager_slot) == 0x10);
static_assert(offsetof(StatusControl, player) == 0x18);
static_assert(offsetof(StatusControl, effects) == 0x20);
static_assert(offsetof(StatusControl, mask) == 0x28);
static_assert(offsetof(StatusControl, tag) == 0x2C);

std::optional<StatusControl> current_control(const Process& process, std::uintptr_t expected_player,
                                             std::uint32_t mask) {
    if (!process.writer() || !process.alive() || !process.base() || !expected_player || !mask || (mask & ~all_status_immunities))
        return std::nullopt;
    const auto world_slot = process.base() + profile::world_char;
    const auto data_slot = process.base() + profile::game_data;
    const auto game_manager_slot = process.base() + profile::game_manager;
    const auto player = process.ptr(process.ptr(world_slot) + 0x80);
    const auto effects = process.ptr(player + effects_offset);
    const auto settings = process.ptr(process.ptr(data_slot) + 0x58);
    if (player != expected_player || !effects || process.read<std::uint8_t>(settings + 0x20) != 1 ||
        process.read<std::uint8_t>(process.ptr(game_manager_slot) + 0xB1C) != 0) return std::nullopt;
    return StatusControl{world_slot, data_slot, game_manager_slot, player, effects, mask, control_tag};
}

std::vector<std::uint8_t> predicate(std::uintptr_t control, std::uintptr_t continuation) {
    std::vector<std::uint8_t> code;
    std::vector<std::size_t> branches;
    const auto bytes = [&](std::initializer_list<std::uint8_t> values) { code.insert(code.end(), values); };
    const auto immediate = [&]<class T>(T value) {
        const auto raw = std::bit_cast<std::array<std::uint8_t, sizeof(T)>>(value);
        code.insert(code.end(), raw.begin(), raw.end());
    };
    const auto original = [&](std::uint8_t condition) {
        bytes({0x0F, condition});
        branches.push_back(code.size());
        immediate(std::int32_t{0});
    };
    const auto reject_null_r11 = [&] {
        bytes({0x4D, 0x85, 0xDB}); // test r11, r11
        original(0x84);
    };

    // Only this predicate runs with RCX = the target SpecialEffect manager and
    // EDX = status index. Preserve both inputs for the game's original path.
    bytes({0x83, 0xFA, 0x04}); // cmp edx, 4
    original(0x87);
    bytes({0x49, 0xBA}); // mov r10, control
    immediate(control);
    bytes({0x41, 0x81, 0x7A, 0x2C}); // cmp dword ptr [r10+2Ch], control_tag
    immediate(control_tag);
    original(0x85);
    bytes({0x41, 0x0F, 0xA3, 0x52, 0x28}); // bt dword ptr [r10+28h], edx
    original(0x83);
    bytes({0x49, 0x3B, 0x4A, 0x20}); // cmp rcx, [r10+20h]
    original(0x85);

    bytes({0x4D, 0x8B, 0x1A, 0x4D, 0x8B, 0x1B}); // r11 = *world_slot
    reject_null_r11();
    bytes({0x4D, 0x8B, 0x9B, 0x80, 0x00, 0x00, 0x00}); // r11 = current local player
    bytes({0x4D, 0x3B, 0x5A, 0x18}); // cmp r11, [r10+18h]
    original(0x85);
    bytes({0x49, 0x3B, 0x8B, 0xC8, 0x11, 0x00, 0x00}); // cmp rcx, [r11+11C8h]
    original(0x85);

    bytes({0x4D, 0x8B, 0x5A, 0x10, 0x4D, 0x8B, 0x1B}); // r11 = *game_manager_slot
    reject_null_r11();
    bytes({0x41, 0x80, 0xBB, 0x1C, 0x0B, 0x00, 0x00, 0x00}); // cmp byte ptr [r11+B1Ch], 0
    original(0x85);
    bytes({0x4D, 0x8B, 0x5A, 0x08, 0x4D, 0x8B, 0x1B}); // r11 = *data_slot
    reject_null_r11();
    bytes({0x4D, 0x8B, 0x5B, 0x58}); // r11 = current game settings
    reject_null_r11();
    bytes({0x41, 0x80, 0x7B, 0x20, 0x01}); // cmp byte ptr [r11+20h], 1
    original(0x85);
    bytes({0xB8, 0x01, 0x00, 0x00, 0x00, 0xC3}); // mov eax, 1; ret

    // Execute the exact stolen prologue before jumping to the shared predicate.
    const auto original_start = code.size();
    code.insert(code.end(), original_entry.begin(), original_entry.end());
    bytes({0xFF, 0x25, 0x00, 0x00, 0x00, 0x00}); // jmp qword ptr [rip]
    immediate(continuation);
    for (const auto offset : branches) {
        const auto displacement = static_cast<std::int32_t>(original_start - offset - sizeof(std::int32_t));
        std::memcpy(code.data() + offset, &displacement, sizeof(displacement));
    }
    return code;
}

bool remote_read(HANDLE process, std::uintptr_t address, void* data, std::size_t size) {
    SIZE_T actual{};
    return ReadProcessMemory(process, reinterpret_cast<const void*>(address), data, size, &actual) && actual == size;
}

bool remote_write(HANDLE process, std::uintptr_t address, const void* data, std::size_t size) {
    SIZE_T actual{};
    return WriteProcessMemory(process, reinterpret_cast<void*>(address), data, size, &actual) && actual == size;
}

bool has_bytes(HANDLE process, std::uintptr_t address, const std::array<std::uint8_t, 16>& bytes) {
    std::array<std::uint8_t, 16> current{};
    return remote_read(process, address, current.data(), current.size()) && current == bytes;
}

bool own_allocation(HANDLE process, std::uintptr_t address) {
    MEMORY_BASIC_INFORMATION allocation{};
    return VirtualQueryEx(process, reinterpret_cast<const void*>(address), &allocation, sizeof(allocation)) == sizeof(allocation) &&
           allocation.AllocationBase == reinterpret_cast<const void*>(address) && allocation.State == MEM_COMMIT &&
           allocation.Type == MEM_PRIVATE;
}

class SuspendedThreads {
public:
    ~SuspendedThreads() {
        for (const auto& thread : threads_) {
            if (thread.suspended) ResumeThread(thread.handle);
            CloseHandle(thread.handle);
        }
    }

    bool capture(DWORD pid) {
        if (!pid || pid == GetCurrentProcessId()) return false;
        for (unsigned attempt = 0; attempt < 4; ++attempt) {
            const auto before = threads_.size();
            Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0));
            THREADENTRY32 entry{};
            entry.dwSize = sizeof(entry);
            if (!snapshot || !Thread32First(snapshot.get(), &entry)) return false;
            do {
                if (entry.th32OwnerProcessID != pid) continue;
                const auto known = std::ranges::find_if(threads_, [&](const auto& thread) {
                    return thread.id == entry.th32ThreadID && WaitForSingleObject(thread.handle, 0) == WAIT_TIMEOUT;
                });
                if (known != threads_.end()) continue;
                if (!suspend(entry.th32ThreadID, pid)) return false;
            } while (Thread32Next(snapshot.get(), &entry));
            if (GetLastError() != ERROR_NO_MORE_FILES) return false;
            if (!threads_.empty() && before == threads_.size()) return true;
        }
        return false;
    }

    bool outside(std::uintptr_t first, std::size_t first_size, std::uintptr_t second = 0, std::size_t second_size = 0) const {
        for (const auto& thread : threads_) {
            if (WaitForSingleObject(thread.handle, 0) == WAIT_OBJECT_0) continue;
            CONTEXT context{};
            context.ContextFlags = CONTEXT_CONTROL;
            if (!GetThreadContext(thread.handle, &context)) return false;
            const auto ip = context.Rip;
            if ((ip >= first && ip - first < first_size) || (ip >= second && ip - second < second_size)) return false;
        }
        return true;
    }

private:
    struct Thread {
        DWORD id;
        HANDLE handle;
        bool suspended;
    };

    bool suspend(DWORD id, DWORD pid) {
        constexpr DWORD rights = THREAD_QUERY_LIMITED_INFORMATION | THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | SYNCHRONIZE;
        HANDLE thread = OpenThread(rights, FALSE, id);
        if (!thread) return GetLastError() == ERROR_INVALID_PARAMETER;
        const auto owner = GetProcessIdOfThread(thread);
        if (owner != pid) {
            const bool safely_skipped = owner != 0 || WaitForSingleObject(thread, 0) == WAIT_OBJECT_0;
            CloseHandle(thread);
            return safely_skipped;
        }
        try {
            threads_.push_back({id, thread, false});
        } catch (...) {
            CloseHandle(thread);
            throw;
        }
        threads_.back().suspended = SuspendThread(thread) != static_cast<DWORD>(-1);
        return threads_.back().suspended || WaitForSingleObject(thread, 0) == WAIT_OBJECT_0;
    }

    std::vector<Thread> threads_;
};

bool write_code(HANDLE process, std::uintptr_t address, const std::array<std::uint8_t, 16>& bytes,
                DWORD& saved_protection) {
    auto* target = reinterpret_cast<void*>(address);
    DWORD previous{};
    if (!VirtualProtectEx(process, target, bytes.size(), PAGE_EXECUTE_READWRITE, &previous)) return false;
    if (!saved_protection) saved_protection = previous;
    const bool written = remote_write(process, address, bytes.data(), bytes.size());
    const bool flushed = FlushInstructionCache(process, target, bytes.size());
    DWORD ignored{};
    const bool protected_again = VirtualProtectEx(process, target, bytes.size(), saved_protection, &ignored);
    return written && flushed && protected_again && has_bytes(process, address, bytes);
}

bool write_mask(HANDLE process, std::uintptr_t parameters, std::uint32_t mask) {
    auto address = parameters + offsetof(StatusControl, mask);
    std::uint32_t verified{};
    return remote_write(process, address, &mask, sizeof(mask)) && remote_read(process, address, &verified, sizeof(verified)) &&
           verified == mask;
}

bool matching_control(HANDLE process, std::uintptr_t address, std::uintptr_t image,
                      std::uintptr_t player, std::uintptr_t manager) {
    StatusControl current{};
    return own_allocation(process, address) && remote_read(process, address, &current, sizeof(current)) &&
           current.tag == control_tag && current.player == player && current.effects == manager &&
           current.world_slot == image + profile::world_char && current.data_slot == image + profile::game_data &&
           current.game_manager_slot == image + profile::game_manager && !(current.mask & ~all_status_immunities);
}

}

bool StatusImmunity::verify(const Process& process) {
    std::array<std::uint8_t, original_entry.size()> bytes{};
    return process.base() && process.read_bytes(process.base() + status_immunity_rva, bytes.data(), bytes.size()) &&
           bytes == original_entry;
}

bool StatusImmunity::set(const Process& process, std::uintptr_t expected_player, std::uint32_t mask) {
    const auto control = current_control(process, expected_player, mask);
    if (!control) return false;
    if (owned()) {
        if (!publication_verified_ || WaitForSingleObject(owner_.get(), 0) != WAIT_TIMEOUT ||
            GetProcessId(owner_.get()) != GetProcessId(process.writer()) ||
            process.base() + status_immunity_rva != entry_ || player_ != control->player || manager_ != control->effects ||
            !has_bytes(owner_.get(), entry_, published_) ||
            !matching_control(owner_.get(), parameters_, process.base(), player_, manager_))
            return false;
        return write_mask(owner_.get(), parameters_, mask);
    }
    if (!verify(process)) return false;

    HANDLE duplicated{};
    const HANDLE self = GetCurrentProcess();
    if (!DuplicateHandle(self, process.writer(), self, &duplicated, 0, FALSE, DUPLICATE_SAME_ACCESS)) return false;
    owner_.reset(duplicated);
    entry_ = process.base() + status_immunity_rva;
    player_ = control->player;
    manager_ = control->effects;
    parameters_ = reinterpret_cast<std::uintptr_t>(
        VirtualAllocEx(duplicated, nullptr, sizeof(StatusControl), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    if (!parameters_) {
        release();
        return false;
    }

    const auto generated = predicate(parameters_, entry_ + original_entry.size());
    code_size_ = generated.size();
    code_ = reinterpret_cast<std::uintptr_t>(
        VirtualAllocEx(duplicated, nullptr, code_size_, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    DWORD ignored{};
    if (!code_ || !remote_write(duplicated, parameters_, &*control, sizeof(*control)) ||
        !remote_write(duplicated, code_, generated.data(), generated.size()) ||
        !VirtualProtectEx(duplicated, reinterpret_cast<void*>(code_), code_size_, PAGE_EXECUTE_READ, &ignored) ||
        !FlushInstructionCache(duplicated, reinterpret_cast<void*>(code_), code_size_)) {
        release();
        return false;
    }

    published_ = {0xFF, 0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x90, 0x90};
    std::memcpy(published_.data() + 6, &code_, sizeof(code_));
    SuspendedThreads stopped;
    if (!stopped.capture(GetProcessId(duplicated)) || !stopped.outside(entry_, original_entry.size()) ||
        !has_bytes(duplicated, entry_, original_entry)) {
        release();
        return false;
    }
    const auto latest = current_control(process, expected_player, mask);
    if (!latest || latest->effects != manager_) {
        release();
        return false;
    }
    entry_write_attempted_ = true;
    publication_verified_ = write_code(duplicated, entry_, published_, original_protection_);
    if (publication_verified_) return true;
    // No game thread has entered our page yet. Keep ownership if recovery
    // cannot establish the original bytes and executable protection.
    if (write_code(duplicated, entry_, original_entry, original_protection_)) release();
    else write_mask(duplicated, parameters_, 0);
    return false;
}

bool StatusImmunity::clear(const Process&) {
    if (!owned()) return true;
    const auto process = owner_.get();
    if (WaitForSingleObject(process, 0) == WAIT_OBJECT_0) {
        release();
        return true;
    }
    if (matching_control(process, parameters_, entry_ - status_immunity_rva, player_, manager_))
        write_mask(process, parameters_, 0);
    if (!entry_write_attempted_) {
        release();
        return true;
    }
    SuspendedThreads stopped;
    if (!stopped.capture(GetProcessId(process)) || !stopped.outside(entry_, original_entry.size(), code_, code_size_))
        return false;
    if (!has_bytes(process, entry_, original_entry) && !has_bytes(process, entry_, published_)) return false;
    if (!write_code(process, entry_, original_entry, original_protection_)) return false;
    release();
    return true;
}

void StatusImmunity::abandon_exited() {
    if (owned() && WaitForSingleObject(owner_.get(), 0) == WAIT_OBJECT_0) release();
}

void StatusImmunity::release() {
    if (code_ && own_allocation(owner_.get(), code_))
        VirtualFreeEx(owner_.get(), reinterpret_cast<void*>(code_), 0, MEM_RELEASE);
    if (parameters_ && own_allocation(owner_.get(), parameters_))
        VirtualFreeEx(owner_.get(), reinterpret_cast<void*>(parameters_), 0, MEM_RELEASE);
    owner_.reset();
    entry_ = code_ = parameters_ = player_ = manager_ = 0;
    code_size_ = 0;
    entry_write_attempted_ = false;
    publication_verified_ = false;
    original_protection_ = 0;
}

}
