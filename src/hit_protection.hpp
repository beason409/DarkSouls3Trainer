#pragma once

#include "process.hpp"

namespace ds3 {

class HitProtection {
public:
    static bool verify(const Process& process);
    bool install(const Process& process, std::uintptr_t player);
    bool clear();
    bool owned() const { return static_cast<bool>(owner_); }
    void abandon_exited();

private:
    void disarm();
    void release();

    Handle owner_;
    std::uintptr_t image_{}, player_{}, code_{}, control_{};
    std::size_t code_size_{};
    DWORD original_protection_{};
    bool entry_write_attempted_{};
};

} // namespace ds3
