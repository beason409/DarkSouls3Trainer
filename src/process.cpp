#include "process.hpp"
#include "profile.hpp"

#include <array>
#include <bcrypt.h>
#include <tlhelp32.h>
#include <vector>

namespace ds3 {

void Handle::reset(HANDLE handle) {
    if (handle_) CloseHandle(handle_);
    handle_ = handle == INVALID_HANDLE_VALUE ? nullptr : handle;
}

DWORD Process::find() {
    Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (!snapshot || !Process32FirstW(snapshot.get(), &entry)) return 0;
    do {
        if (_wcsicmp(entry.szExeFile, L"DarkSoulsIII.exe") == 0) return entry.th32ProcessID;
    } while (Process32NextW(snapshot.get(), &entry));
    return 0;
}

bool Process::attach(DWORD pid) {
    close();
    constexpr DWORD rights = PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ | SYNCHRONIZE;
    reader_.reset(OpenProcess(rights, FALSE, pid));
    if (!reader_) return false;
    std::wstring path(32768, L'\0');
    DWORD length = static_cast<DWORD>(path.size());
    if (!QueryFullProcessImageNameW(reader_.get(), 0, path.data(), &length)) return false;
    path.resize(length);
    path_ = path;

    Handle modules(CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, pid));
    MODULEENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (!modules || !Module32FirstW(modules.get(), &entry)) return false;
    do {
        if (_wcsicmp(entry.szModule, L"DarkSoulsIII.exe") != 0) continue;
        base_ = reinterpret_cast<std::uintptr_t>(entry.modBaseAddr);
        pid_ = pid;
        return true;
    } while (Module32NextW(modules.get(), &entry));
    return false;
}

bool Process::alive() const {
    return pid_ && reader_ && WaitForSingleObject(reader_.get(), 0) == WAIT_TIMEOUT;
}

bool Process::allow_writes() {
    if (!alive()) return false;
    constexpr DWORD rights = PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | PROCESS_VM_WRITE |
                             PROCESS_VM_OPERATION | PROCESS_CREATE_THREAD | SYNCHRONIZE;
    writer_.reset(OpenProcess(rights, FALSE, pid_));
    return writer_ && alive();
}

void Process::close() {
    lock();
    reader_.reset();
    pid_ = 0;
    base_ = 0;
    path_.clear();
}

bool Process::read_bytes(std::uintptr_t address, void* output, std::size_t size) const {
    SIZE_T transferred{};
    return address >= 0x10000 && reader_ &&
           ReadProcessMemory(reader_.get(), reinterpret_cast<const void*>(address), output, size, &transferred) &&
           transferred == size;
}

bool Process::write_bytes(std::uintptr_t address, const void* input, std::size_t size, bool protect) const {
    if (address < 0x10000 || !writer_) return false;
    auto* target = reinterpret_cast<void*>(address);
    DWORD old_protection{};
    if (protect && !VirtualProtectEx(writer_.get(), target, size, PAGE_EXECUTE_READWRITE, &old_protection)) return false;
    SIZE_T transferred{};
    const bool written = WriteProcessMemory(writer_.get(), target, input, size, &transferred) && transferred == size;
    if (protect) {
        FlushInstructionCache(writer_.get(), target, size);
        DWORD ignored{};
        VirtualProtectEx(writer_.get(), target, size, old_protection, &ignored);
    }
    return written;
}

std::uintptr_t Process::ptr(std::uintptr_t address) const {
    return checked_pointer(read<std::uintptr_t>(address).value_or(0));
}

bool verify_image(const std::filesystem::path& path) {
    Handle file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                           FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    LARGE_INTEGER size{};
    if (!file || !GetFileSizeEx(file.get(), &size) || size.QuadPart != 88960032) return false;

    BCRYPT_ALG_HANDLE algorithm{};
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) return false;
    BCRYPT_HASH_HANDLE hash{};
    auto cleanup = [&] {
        if (hash) BCryptDestroyHash(hash);
        BCryptCloseAlgorithmProvider(algorithm, 0);
    };

    DWORD object_size{}, returned{};
    if (BCryptGetProperty(algorithm, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&object_size),
                          sizeof(object_size), &returned, 0) < 0) {
        cleanup();
        return false;
    }
    std::vector<std::uint8_t> object(object_size);
    if (BCryptCreateHash(algorithm, &hash, object.data(), object_size, nullptr, 0, 0) < 0) {
        cleanup();
        return false;
    }
    std::vector<std::uint8_t> buffer(1 << 20);
    auto remaining = size.QuadPart;
    while (remaining > 0) {
        DWORD count{};
        if (!ReadFile(file.get(), buffer.data(), static_cast<DWORD>(buffer.size()), &count, nullptr) || !count ||
            BCryptHashData(hash, buffer.data(), count, 0) < 0) {
            cleanup();
            return false;
        }
        remaining -= count;
    }
    std::array<std::uint8_t, 32> digest{};
    const bool finished = BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0) >= 0;
    cleanup();
    return finished && digest == profile::image_sha256;
}

}
