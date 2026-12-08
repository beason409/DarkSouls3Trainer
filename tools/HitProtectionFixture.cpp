#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <windows.h>

extern "C" {
extern const std::uint8_t Ds3HitProtectionStart[], Ds3HitProtectionControl[], Ds3HitProtectionEnd[];
int RunHitFixture(unsigned type, std::uintptr_t source, std::uintptr_t record, std::uintptr_t code);
void FixtureContinuation(), FixtureUnknown(), FixtureCharacter(), FixtureRejected();
}

asm(R"(
    .intel_syntax noprefix
    .text
    .globl RunHitFixture, FixtureContinuation, FixtureUnknown, FixtureCharacter, FixtureRejected
RunHitFixture:
    push rbx
    push rsi
    mov eax, ecx
    mov rsi, rdx
    mov rbx, r8
    jmp r9
FixtureContinuation:
    lea eax, [rdx + 30]
    jmp .Lreturn
FixtureUnknown:
    mov eax, 10
    jmp .Lreturn
FixtureCharacter:
    mov eax, 20
    jmp .Lreturn
FixtureRejected:
    xor eax, eax
.Lreturn:
    pop rsi
    pop rbx
    ret
    .att_syntax prefix
)");

namespace {

template<class T>
std::uintptr_t address(T* value) {
    return reinterpret_cast<std::uintptr_t>(value);
}

template<std::size_t Size, class T>
void put(std::array<std::uint8_t, Size>& memory, std::size_t offset, T value) {
    std::memcpy(memory.data() + offset, &value, sizeof(value));
}

} // namespace

int main() {
    std::array<std::uint8_t, 16> player{}, other{};
    std::array<std::uint8_t, 0x88> world{};
    std::array<std::uint8_t, 0x28> settings{};
    std::array<std::uint8_t, 0x60> data{};
    std::array<std::uint8_t, 0xb20> manager{};
    std::array<std::uint8_t, 0x190> record{};
    std::array<std::uint8_t, 0x4f0> projectile{};
    constexpr std::uint32_t local_handle = 0x10010;
    put(player, 8, local_handle);
    put(world, 0x80, address(player.data()));
    put(data, 0x58, address(settings.data()));
    put(record, 0x188, address(player.data()));
    settings[0x20] = 1;

    const auto world_slot = address(world.data());
    const auto data_slot = address(data.data());
    const auto manager_slot = address(manager.data());
    std::array control{address(&world_slot), address(&data_slot), address(&manager_slot), address(player.data()),
                       address(FixtureContinuation), address(FixtureUnknown), address(FixtureCharacter),
                       address(FixtureRejected)};
    const auto start = address(Ds3HitProtectionStart);
    const auto length = address(Ds3HitProtectionEnd) - start;
    const auto pointer_offset = address(Ds3HitProtectionControl) - start;
    if (!length || length > 512 || pointer_offset > length || length - pointer_offset != sizeof(std::uintptr_t))
        return 1;
    auto* code = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, length, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    if (!code) return 1;
    const auto control_pointer = address(control.data());
    std::memcpy(code, Ds3HitProtectionStart, length);
    std::memcpy(code + pointer_offset, &control_pointer, sizeof(control_pointer));
    DWORD previous{};
    if (!VirtualProtect(code, length, PAGE_EXECUTE_READ, &previous) ||
        !FlushInstructionCache(GetCurrentProcess(), code, length)) {
        VirtualFree(code, 0, MEM_RELEASE);
        return 1;
    }

    int failures{};
    const auto check = [&](unsigned type, const auto& source, int expected, const char* reason) {
        if (RunHitFixture(type, address(source.data()), address(record.data()), address(code)) != expected) {
            std::fprintf(stderr, "%s\n", reason);
            ++failures;
        }
    };
    check(1, other, 0, "Foreign character hits are rejected.");
    check(1, player, 20, "Self-sourced hits take the original character branch.");
    check(2, other, 0, "Foreign object hits are rejected.");
    check(0, other, 10, "Unclassified hits take the original branch.");
    check(4, other, 33, "Other source types keep the original dispatch state.");
    put(projectile, 0x4ec, local_handle);
    check(3, projectile, 32, "Player-owned projectiles use the original dispatch.");
    put(projectile, 0x4ec, local_handle + 1);
    check(3, projectile, 0, "Foreign projectiles are rejected.");
    put(projectile, 0x4ec, UINT32_MAX);
    check(3, projectile, 0, "Ownerless projectiles are rejected.");
    put(record, 0x188, address(other.data()));
    check(1, player, 20, "The player's attacks against other actors are unaffected.");
    check(2, player, 31, "Other targets keep the original object dispatch state.");
    put(record, 0x188, address(player.data()));

    manager[0xb1c] = 1;
    check(1, other, 20, "The guard is dormant in an online session.");
    manager[0xb1c] = 0;
    settings[0x20] = 0;
    check(1, other, 20, "The guard is dormant without offline launch.");
    settings[0x20] = 1;
    put(world, 0x80, address(other.data()));
    check(1, other, 20, "The guard is dormant for a replaced actor.");
    put(world, 0x80, address(player.data()));
    control[3] = 0;
    check(1, other, 20, "Disarming restores native dispatch.");

    VirtualFree(code, 0, MEM_RELEASE);
    if (!failures) std::puts("God Mode hit dispatch checks passed.");
    return failures ? 1 : 0;
}
