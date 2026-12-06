#pragma once

#include <chrono>

#ifdef DS3_ITEM_TIMING
#include <cstdio>
#include <mutex>
#include <vector>
#include <windows.h>
#endif

namespace ds3::item_timing {

using Clock = std::chrono::steady_clock;
using Time = Clock::time_point;

#ifdef DS3_ITEM_TIMING
class Samples {
public:
    Samples() {
        const DWORD size = GetEnvironmentVariableW(L"DS3_ITEM_TIMING_FILE", path, MAX_PATH);
        enabled = size > 0 && size < MAX_PATH;
        if (enabled) entries.reserve(2048);
    }

    ~Samples() {
        if (!enabled) return;
        if (auto* file = _wfopen(path, L"wb")) {
            std::fputs("stage\tms\n", file);
            for (const auto& entry : entries)
                std::fprintf(file, "%s\t%.6f\n", entry.stage, entry.milliseconds);
            std::fclose(file);
        }
    }

    void add(const char* stage, double milliseconds) {
        const std::scoped_lock lock(mutex);
        if (entries.size() < 32768) entries.push_back({stage, milliseconds});
    }

    bool enabled{};

private:
    struct Entry { const char* stage; double milliseconds; };
    wchar_t path[MAX_PATH]{};
    std::mutex mutex;
    std::vector<Entry> entries;
};

inline Samples& samples() {
    static Samples values;
    return values;
}

inline Time now() { return samples().enabled ? Clock::now() : Time{}; }

inline void mark(const char* stage, Time start) {
    if (start != Time{}) samples().add(stage, std::chrono::duration<double, std::milli>(Clock::now() - start).count());
}
#else
inline Time now() { return {}; }
inline void mark(const char*, Time) {}
#endif

class Scope {
public:
    explicit Scope(const char* stage) : stage(stage), start(now()) {}
    ~Scope() { mark(stage, start); }

    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

private:
    const char* stage;
    Time start;
};

} // namespace ds3::item_timing
