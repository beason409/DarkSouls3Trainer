// Run against a synthetic in-process actor and clock configuration only.
#include "../src/status_immunity.cpp"

#include <cstdio>

namespace ds3 {

int run_status_fixture() {
    constexpr int native_result = 73;
    int original_native_result = native_result;
    std::array<std::uintptr_t, 2> effects{0, reinterpret_cast<std::uintptr_t>(&original_native_result)};
    auto enemy_effects = effects;
    std::array<std::uint8_t, 0x1200> player{};
    std::array<std::uint8_t, 0x90> world{};
    std::array<std::uint8_t, 0x60> data{};
    std::array<std::uint8_t, 0x30> settings{};
    std::array<std::uint8_t, 0xB20> game_manager{};

    auto world_pointer = reinterpret_cast<std::uintptr_t>(world.data());
    auto data_pointer = reinterpret_cast<std::uintptr_t>(data.data());
    auto manager_pointer = reinterpret_cast<std::uintptr_t>(game_manager.data());
    auto player_pointer = reinterpret_cast<std::uintptr_t>(player.data());
    auto effect_pointer = reinterpret_cast<std::uintptr_t>(effects.data());
    auto settings_pointer = reinterpret_cast<std::uintptr_t>(settings.data());
    const auto store = [](auto& destination, std::size_t offset, std::uintptr_t value) {
        std::memcpy(destination.data() + offset, &value, sizeof(value));
    };
    store(world, 0x80, player_pointer);
    store(player, 0x11C8, effect_pointer);
    store(data, 0x58, settings_pointer);
    settings[0x20] = 1;

    StatusControl control{
        reinterpret_cast<std::uintptr_t>(&world_pointer), reinterpret_cast<std::uintptr_t>(&data_pointer),
        reinterpret_cast<std::uintptr_t>(&manager_pointer), player_pointer, effect_pointer, all_status_immunities, control_tag,
    };

    auto* page = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    if (!page) return 1;
    auto* continuation = page + 0x200;
    // Model the code after the exact stolen prologue. Read RBX loaded by the
    // prologue, then restore its saved nonvolatile registers and stack.
    constexpr std::uint8_t original_tail[]{0x8B, 0x03, 0x48, 0x83, 0xC4, 0x20, 0x5F, 0x48, 0x8B, 0x5C, 0x24, 0x08, 0xC3};
    const auto generated = predicate(reinterpret_cast<std::uintptr_t>(&control), reinterpret_cast<std::uintptr_t>(continuation));
    if (generated.size() >= 0x200) {
        VirtualFree(page, 0, MEM_RELEASE);
        return 2;
    }
    std::memcpy(page, generated.data(), generated.size());
    std::memcpy(continuation, original_tail, sizeof(original_tail));
    DWORD ignored{};
    if (!VirtualProtect(page, 4096, PAGE_EXECUTE_READ, &ignored) || !FlushInstructionCache(GetCurrentProcess(), page, 4096)) {
        VirtualFree(page, 0, MEM_RELEASE);
        return 3;
    }
    using Predicate = int(*)(void*, std::uint32_t);
    const auto test = reinterpret_cast<Predicate>(page);
    bool passed = true;
    for (std::uint32_t index = 0; index < 5; ++index) {
        control.mask = 1u << index;
        for (std::uint32_t other = 0; other < 5; ++other)
            passed &= test(effects.data(), other) == (index == other ? 1 : native_result);
        passed &= test(enemy_effects.data(), index) == native_result;
    }
    control.mask = all_status_immunities;
    for (std::uint32_t index = 0; index < 5; ++index) passed &= test(effects.data(), index) == 1;
    passed &= test(effects.data(), 5) == native_result;
    passed &= test(effects.data(), UINT32_MAX) == native_result;
    settings[0x20] = 0;
    passed &= test(effects.data(), 0) == native_result;
    settings[0x20] = 1;
    game_manager[0xB1C] = 1;
    passed &= test(effects.data(), 0) == native_result;
    game_manager[0xB1C] = 0;
    store(player, 0x11C8, reinterpret_cast<std::uintptr_t>(enemy_effects.data()));
    passed &= test(effects.data(), 0) == native_result;
    store(player, 0x11C8, effect_pointer);
    store(world, 0x80, 0);
    passed &= test(effects.data(), 0) == native_result;
    store(world, 0x80, player_pointer);
    world_pointer = 0;
    passed &= test(effects.data(), 0) == native_result;
    world_pointer = reinterpret_cast<std::uintptr_t>(world.data());
    data_pointer = 0;
    passed &= test(effects.data(), 0) == native_result;
    data_pointer = reinterpret_cast<std::uintptr_t>(data.data());
    manager_pointer = 0;
    passed &= test(effects.data(), 0) == native_result;
    manager_pointer = reinterpret_cast<std::uintptr_t>(game_manager.data());
    store(data, 0x58, 0);
    passed &= test(effects.data(), 0) == native_result;
    store(data, 0x58, settings_pointer);
    control.tag = 0;
    passed &= test(effects.data(), 0) == native_result;
    control.tag = control_tag;
    control.mask = 0;
    passed &= test(effects.data(), 0) == native_result;

    VirtualFree(page, 0, MEM_RELEASE);
    if (passed) std::puts("Status predicate fixture passed 47 checks (mock actor only).");
    return passed ? 0 : 4;
}

}

int main() { return ds3::run_status_fixture(); }
