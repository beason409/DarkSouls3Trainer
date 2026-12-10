#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <windows.h>

extern "C" {
extern const std::uint8_t Ds3ActionSpeedStart[], Ds3ActionSpeedControllerStart[],
                          Ds3ActionSpeedControl[], Ds3ActionSpeedEnd[];
float RunActionSpeedFixture(std::uintptr_t behavior, std::uintptr_t code, float duration);
float RunActionSpeedControllerFixture(std::uintptr_t character, std::uintptr_t code, float scene_duration);
void ActionSpeedFixtureContinuation(), ActionSpeedControllerFixtureContinuation();
}

namespace {

template<class T>
std::uintptr_t address(T* value) {
    return reinterpret_cast<std::uintptr_t>(value);
}

template<class T>
void put(auto& memory, std::size_t offset, T value) {
    std::memcpy(memory.data() + offset, &value, sizeof(value));
}

struct Control {
    std::uintptr_t world_slot, game_data_slot, game_manager_slot, loading_flags;
    std::uintptr_t player, behavior, physics, continuation;
    float requested;
    std::uintptr_t controller_continuation;
    std::uint64_t cached_durations;
};
static_assert(offsetof(Control, continuation) == 0x38 && offsetof(Control, requested) == 0x40 &&
              offsetof(Control, controller_continuation) == 0x48 && offsetof(Control, cached_durations) == 0x50);

constexpr std::uint32_t map_ground = 0x00000011;
constexpr std::uint32_t platform = 0x2000009a;
constexpr std::uint32_t no_contact = UINT32_MAX;
constexpr float behavior_duration = 0.125f;
constexpr float scaled_rate = 1.5f, native_rate = 0.625f;
constexpr float scaled_duration = behavior_duration * scaled_rate * 0.5f;
constexpr float native_duration = behavior_duration * native_rate * 0.5f;
constexpr float scene_duration = 0.0625f;
constexpr std::uint64_t durations = (std::uint64_t{std::bit_cast<std::uint32_t>(native_duration)} << 32) |
                                     std::bit_cast<std::uint32_t>(scaled_duration);

struct Fixture {
    std::array<std::uint8_t, 0x88> world{};
    std::array<std::uint8_t, 0x60> data{};
    std::array<std::uint8_t, 0x28> settings{};
    std::array<std::uint8_t, 0xb20> manager{};
    std::array<std::uint8_t, 0x1f98> player{};
    std::array<std::uint8_t, 0x70> modules{};
    std::array<std::uint8_t, 0xa60> behavior{};
    std::array<std::uint8_t, 0x288> physics{};
    std::array<std::uint8_t, 0x30> behavior_character{};
    std::array<std::uint8_t, 0xdd> havok_character{};
    std::uint32_t loading{};
    std::uintptr_t world_pointer = address(world.data());
    std::uintptr_t data_pointer = address(data.data());
    std::uintptr_t manager_pointer = address(manager.data());
    Control control{address(&world_pointer), address(&data_pointer), address(&manager_pointer), address(&loading),
                    address(player.data()), address(behavior.data()), address(physics.data()),
                    address(ActionSpeedFixtureContinuation), 3.0f,
                    address(ActionSpeedControllerFixtureContinuation), 0};

    Fixture() {
        put(world, 0x80, control.player);
        put(data, 0x58, address(settings.data()));
        settings[0x20] = 1;
        put(player, 0x1f90, address(modules.data()));
        put(modules, 0x28, control.behavior);
        put(modules, 0x68, control.physics);
        put(behavior, 8, control.player);
        put(behavior, 0x10, address(behavior_character.data()));
        put(behavior_character, 0x28, address(havok_character.data()));
        put(behavior, 0xa58, 1.25f);
        put(behavior, 0x960, 0.5f);
        put(behavior, 0x938, 0.5f);
        behavior[0xa67] = 1;
        override_duration(scaled_duration);
        support(map_ground, map_ground);
    }

    void support(std::uint32_t current, std::uint32_t previous) {
        put(physics, 0x214, current);
        put(physics, 0x284, previous);
    }

    void override_duration(float value) {
        put(havok_character, 0xd8, value);
        havok_character[0xdc] = 1;
    }
};

} // namespace

int main() {
    Fixture fixture;
    const auto start = address(Ds3ActionSpeedStart);
    const auto length = address(Ds3ActionSpeedEnd) - start;
    const auto pointer_offset = address(Ds3ActionSpeedControl) - start;
    const auto controller_offset = address(Ds3ActionSpeedControllerStart) - start;
    if (!length || length > 1024 || !controller_offset || controller_offset >= pointer_offset ||
        pointer_offset > length || length - pointer_offset != sizeof(std::uintptr_t))
        return 1;
    auto* code = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, length, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    if (!code) return 1;
    const auto control_pointer = address(&fixture.control);
    std::memcpy(code, Ds3ActionSpeedStart, length);
    std::memcpy(code + pointer_offset, &control_pointer, sizeof(control_pointer));
    DWORD previous_protection{};
    if (!VirtualProtect(code, length, PAGE_EXECUTE_READ, &previous_protection) ||
        !FlushInstructionCache(GetCurrentProcess(), code, length)) {
        VirtualFree(code, 0, MEM_RELEASE);
        return 1;
    }

    int failures{};
    const auto check = [&](float expected, float actual, const char* reason) {
        if (actual != expected) {
            std::fprintf(stderr, "%s (expected %.3f, got %.3f)\n", reason, expected, actual);
            ++failures;
        }
    };
    const auto behavior = [&](float expected, const char* reason, std::uintptr_t module = 0) {
        check(expected, RunActionSpeedFixture(module ? module : fixture.control.behavior, address(code),
                                              behavior_duration), reason);
    };
    const auto controller = [&](float expected, const char* reason, std::uintptr_t character = 0) {
        check(expected, RunActionSpeedControllerFixture(character ? character : address(fixture.havok_character.data()),
                                                        address(code + controller_offset), scene_duration), reason);
    };
    controller(scaled_duration, "A character's override is preserved without a matching sample");
    behavior(scaled_rate, "The requested multiplier works on ordinary ground and preserves the transient factor");
    if (fixture.control.cached_durations != durations) {
        std::fputs("The pair must contain the exact scaled and native character durations.\n", stderr);
        ++failures;
    }
    controller(native_duration, "The local controller uses the native character duration");
    fixture.support(platform, map_ground);
    behavior(scaled_rate, "Boarding a platform preserves the requested animation rate");
    controller(native_duration, "Boarding leaves the physics controller on the native duration");
    fixture.support(platform, platform);
    behavior(scaled_rate, "Riding a platform preserves the requested animation rate");
    controller(native_duration, "Riding leaves the physics controller on the native duration");
    fixture.support(no_contact, platform);
    behavior(scaled_rate, "A transiently cleared contact preserves the requested animation rate");
    controller(native_duration, "The controller stays native during the contact snapshot update");
    fixture.support(map_ground, platform);
    behavior(scaled_rate, "Leaving a platform preserves the requested animation rate");
    controller(native_duration, "Leaving a platform preserves the native controller duration");
    fixture.support(map_ground, map_ground);
    behavior(scaled_rate, "The animation rate stays accelerated on ordinary ground");

    auto foreign_character = fixture.havok_character;
    controller(scaled_duration, "Another Havok character keeps its original duration", address(foreign_character.data()));
    fixture.override_duration(0.25f);
    controller(0.25f, "An unrelated native duration is not replaced by an older sample");
    fixture.override_duration(scaled_duration);
    fixture.havok_character[0xdc] = 0;
    controller(scene_duration, "A character with no override uses the scene duration");
    fixture.havok_character[0xdc] = 1;

    fixture.control.cached_durations = 0;
    fixture.behavior[0xa61] = 1;
    behavior(scaled_rate, "The native pause branch does not alter the selected animation multiplier");
    controller(scaled_duration, "A paused behavior cannot publish an accelerated duration");
    fixture.behavior[0xa61] = 0;
    fixture.behavior[0xa67] = 0;
    behavior(scaled_rate, "The controller override flag does not alter the selected animation multiplier");
    controller(scaled_duration, "A behavior without an override cannot publish a duration");
    fixture.behavior[0xa67] = 1;

    fixture.control.requested = 0.0f;
    behavior(native_rate, "A disabled request uses the original factors");
    controller(scaled_duration, "A disabled request leaves an existing override alone");
    fixture.control.requested = 3.0f;
    behavior(scaled_rate, "Re-enabling restores the requested factor");
    fixture.loading = 1;
    controller(scaled_duration, "Loading prevents a stale sample from overriding the controller");
    behavior(native_rate, "Loading uses the original factors");
    fixture.loading = 0;
    behavior(scaled_rate, "A ready character can publish a new duration after loading");
    fixture.manager[0xb1c] = 1;
    controller(scaled_duration, "An online session prevents an existing sample from overriding the controller");
    behavior(native_rate, "Online play uses the original factors");
    fixture.manager[0xb1c] = 0;
    fixture.settings[0x20] = 0;
    behavior(native_rate, "An unverified launch mode uses the original factors");
    fixture.settings[0x20] = 1;

    auto foreign_behavior = fixture.behavior;
    behavior(native_rate, "Another character's behavior uses the original factors", address(foreign_behavior.data()));
    put(fixture.behavior, 8, std::uintptr_t{});
    behavior(native_rate, "A behavior without its recorded actor uses the original factors");
    put(fixture.behavior, 8, fixture.control.player);
    put(fixture.world, 0x80, std::uintptr_t{});
    behavior(native_rate, "A departing local actor uses the original factors");
    put(fixture.world, 0x80, fixture.control.player);
    put(fixture.player, 0x1f90, std::uintptr_t{});
    behavior(native_rate, "Absent modules use the original factors");
    put(fixture.player, 0x1f90, address(fixture.modules.data()));
    put(fixture.modules, 0x28, address(foreign_behavior.data()));
    behavior(native_rate, "A replaced behavior module uses the original factors");
    put(fixture.modules, 0x28, fixture.control.behavior);
    put(fixture.modules, 0x68, std::uintptr_t{});
    behavior(native_rate, "Absent physics uses the original factors");
    put(fixture.modules, 0x68, fixture.control.physics);
    behavior(scaled_rate, "Revalidated modules resume the requested multiplier");
    put(fixture.behavior, 0x960, 0.25f);
    behavior(0.75f, "A changed native transient factor is read from the live behavior data");
    fixture.override_duration(scaled_duration / 2);
    controller(native_duration / 2, "A changed native transient factor still reaches the physics controller");

    VirtualFree(code, 0, MEM_RELEASE);
    if (!failures) std::puts("Action Speed animation and physics duration checks passed.");
    return failures ? 1 : 0;
}
