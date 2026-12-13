#include "override_journal.hpp"

#include <array>
#include <cstdio>
#include <cstring>

using ds3::Action;
using ds3::Ownership;
using ds3::OverrideJournal;
using ds3::WriteField;

namespace {

struct FixtureMemory {
    mutable std::array<std::uint8_t, 16> bytes{};
    mutable bool fail_after_write{};

    bool read_bytes(std::uintptr_t address, void* value, std::size_t size) const {
        if (address >= bytes.size() || size > bytes.size() - address) return false;
        std::memcpy(value, bytes.data() + address, size);
        return true;
    }

    bool write_bytes(std::uintptr_t address, const void* value, std::size_t size, bool) const {
        if (address >= bytes.size() || size > bytes.size() - address) return false;
        std::memcpy(bytes.data() + address, value, size);
        return !std::exchange(fail_after_write, false);
    }
};

int failures{};

void check(bool condition, const char* reason) {
    if (!condition) {
        std::fprintf(stderr, "%s\n", reason);
        ++failures;
    }
}

}

int main() {
    FixtureMemory mem;
    OverrideJournal journal;
    const auto current = [](const ds3::WriteOwner&) { return Ownership::current; };
    constexpr WriteField damage{1, {ds3::OwnerKind::stats, 2, 3, 4}, 0x06, 1};
    constexpr WriteField stamina{1, damage.owner, 0x10, 1};
    mem.bytes[1] = 0x80;
    check(journal.acquire(mem, Action::health, damage, 0x06), "health writes the owned bits");
    check(journal.acquire(mem, Action::focus, damage, 0x06), "a second action can claim the same field");
    check(journal.acquire(mem, Action::stamina, stamina, 0x10), "disjoint bit masks may coexist");
    check(journal.release(mem, Action::health, current) && mem.bytes[1] == 0x96, "shared claim stays in effect");
    mem.bytes[1] ^= 0x80;
    check(journal.release(mem, Action::focus, current) && mem.bytes[1] == 0x10, "last shared claim preserves foreign bits");
    check(journal.release(mem, Action::stamina, current) && mem.bytes[1] == 0 && journal.empty(), "all owned bits restored");

    mem.fail_after_write = true;
    check(!journal.acquire(mem, Action::health, damage, 0x06) && journal.contains(Action::health), "failed write retains original");
    check(!journal.release(mem, Action::health, [](const auto&) { return Ownership::unknown; }) && mem.bytes[1] == 0x06,
          "loading pause keeps the record without touching the old object");
    check(journal.release(mem, Action::health, current) && mem.bytes[1] == 0, "restore retries after the actor returns");

    check(journal.acquire(mem, Action::health, damage, 0x06), "stage source conflict");
    mem.bytes[1] = 0x04;
    check(!journal.release(mem, Action::health, current) && mem.bytes[1] == 0x04, "unexpected value is left alone");
    check(journal.release(mem, Action::health, [](const auto&) { return Ownership::detached; }) && mem.bytes[1] == 0x04,
          "new actor is never restored from the old snapshot");

    constexpr WriteField no_damage{1, damage.owner, 0x02, 1};
    constexpr WriteField standalone_health{1, damage.owner, 0x04, 1};
    mem.bytes[1] = 0x80;
    check(journal.acquire(mem, Action::god_mode, no_damage, 0x02) && mem.bytes[1] == 0x82,
          "God Mode owns damage protection independently of the other health flag");
    check(journal.acquire(mem, Action::health, no_damage, 0x02) &&
          journal.acquire(mem, Action::health, standalone_health, 0x04) && mem.bytes[1] == 0x86,
          "God Mode and Infinite Health share their damage flag");
    check(journal.release(mem, Action::god_mode, current) && mem.bytes[1] == 0x86,
          "Turning off God Mode preserves standalone health protection");
    check(journal.acquire(mem, Action::god_mode, no_damage, 0x02) &&
          journal.release(mem, Action::health, current) && mem.bytes[1] == 0x82,
          "Turning off Infinite Health preserves the God Mode claim");
    check(journal.release(mem, Action::god_mode, current) && mem.bytes[1] == 0x80 && journal.empty(),
          "The last damage claim restores the original bits");

    constexpr WriteField wallet{4, {ds3::OwnerKind::attributes, 4, 3, 4}, UINT32_MAX, 4};
    check(!journal.acquire(mem, Action::souls_add, wallet, 500, 1), "failed expected-value check cannot write");
    check(journal.acquire(mem, Action::souls_add, wallet, 500, 0), "apply checked persistent edit");
    journal.commit(Action::souls_add);
    unsigned balance{};
    check(journal.empty() && mem.read_bytes(wallet.address, &balance, sizeof(balance)) && balance == 500,
          "confirmed persistent edit commits without a restore record");

    constexpr ds3::WriteOwner table{ds3::OwnerKind::drop_table, 42};
    mem.bytes.fill(0);
    for (const unsigned address : {8u, 0u, 12u, 2u, 10u}) {
        mem.bytes[address] = 17;
        check(journal.acquire(mem, Action::drop_rate, {address, table, UINT16_MAX, 2}, 0, 17),
              "out-of-order adjacent weights are independent");
    }
    check(!journal.acquire(mem, Action::health, {7, table, UINT16_MAX, 2}, 0),
          "a field starting in a gap cannot overlap the next range");
    check(!journal.acquire(mem, Action::health, {9, table, 0xff, 1}, 0),
          "a field starting inside a range cannot slip past the index");
    check(journal.release(mem, Action::drop_rate, current) && journal.empty(),
          "out-of-order journal release completes");
    for (const unsigned address : {8u, 0u, 12u, 2u, 10u})
        check(mem.bytes[address] == 17, "each weight restores its own original value");
    if (!failures) std::puts("Override and commit checks passed.");
    return failures ? 1 : 0;
}
