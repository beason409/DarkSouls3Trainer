#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <windows.h>

namespace ds3 {

class Handle {
public:
    Handle() = default;
    explicit Handle(HANDLE handle) : handle_(handle == INVALID_HANDLE_VALUE ? nullptr : handle) {}
    ~Handle() { reset(); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    void reset(HANDLE handle = nullptr);
    HANDLE get() const { return handle_; }
    explicit operator bool() const { return handle_ != nullptr; }

private:
    HANDLE handle_{};
};

class Process {
public:
    static DWORD find();
    bool attach(DWORD pid);
    bool alive() const;
    bool allow_writes();
    void lock() { writer_.reset(); }
    void close();
    HANDLE writer() const { return writer_.get(); }
    std::uintptr_t base() const { return base_; }
    const std::filesystem::path& path() const { return path_; }

    bool read_bytes(std::uintptr_t address, void* output, std::size_t size) const;
    bool write_bytes(std::uintptr_t address, const void* input, std::size_t size, bool protect = false) const;

    template<class T> std::optional<T> read(std::uintptr_t address) const {
        T result{};
        if (!read_bytes(address, &result, sizeof(T))) return std::nullopt;
        return result;
    }

    template<class T> bool write(std::uintptr_t address, const T& value) const {
        return write_bytes(address, &value, sizeof(T));
    }

    std::uintptr_t ptr(std::uintptr_t address) const;
    static constexpr std::uintptr_t checked_pointer(std::uintptr_t value) {
        return value >= 0x10000 && value < 0x0000800000000000ULL && !(value & 7) ? value : 0;
    }

private:
    Handle reader_;
    Handle writer_;
    DWORD pid_{};
    std::uintptr_t base_{};
    std::filesystem::path path_;
};

bool verify_image(const std::filesystem::path& path);

}
