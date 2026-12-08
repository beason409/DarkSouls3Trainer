#pragma once

#include "process.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <tlhelp32.h>
#include <vector>

namespace ds3::code_patch {

inline bool remote_read(HANDLE process, std::uintptr_t address, void* data, std::size_t size) {
    SIZE_T actual{};
    return ReadProcessMemory(process, reinterpret_cast<const void*>(address), data, size, &actual) && actual == size;
}

inline bool remote_write(HANDLE process, std::uintptr_t address, const void* data, std::size_t size) {
    SIZE_T actual{};
    return WriteProcessMemory(process, reinterpret_cast<void*>(address), data, size, &actual) && actual == size;
}

template<std::size_t Size>
bool has_bytes(HANDLE process, std::uintptr_t address, const std::array<std::uint8_t, Size>& expected) {
    std::array<std::uint8_t, Size> current{};
    return remote_read(process, address, current.data(), current.size()) && current == expected;
}

inline bool own_allocation(HANDLE process, std::uintptr_t address) {
    MEMORY_BASIC_INFORMATION allocation{};
    return VirtualQueryEx(process, reinterpret_cast<const void*>(address), &allocation, sizeof(allocation)) == sizeof(allocation) &&
           allocation.AllocationBase == reinterpret_cast<const void*>(address) && allocation.State == MEM_COMMIT &&
           allocation.Type == MEM_PRIVATE;
}

template<std::size_t Size>
std::array<std::uint8_t, Size> absolute_jump(std::uintptr_t destination) {
    static_assert(Size >= 14 && sizeof(destination) == 8);
    std::array<std::uint8_t, Size> jump{0xff, 0x25, 0, 0, 0, 0};
    std::memcpy(jump.data() + 6, &destination, sizeof(destination));
    std::fill(jump.begin() + 14, jump.end(), 0x90);
    return jump;
}

class SuspendedThreads {
public:
    SuspendedThreads() = default;
    SuspendedThreads(const SuspendedThreads&) = delete;
    SuspendedThreads& operator=(const SuspendedThreads&) = delete;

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

template<std::size_t Size>
bool write_code(HANDLE process, std::uintptr_t address, const std::array<std::uint8_t, Size>& bytes,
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

} // namespace ds3::code_patch
