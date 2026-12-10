#include "../src/gesture_request.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <windows.h>

namespace {

using ds3::GestureRequest;
using ds3::GestureDispatchControl;
using ds3::GestureReward;
using ds3::gesture_achievement_event;
using ds3::gesture_count;

extern "C" {
extern const std::uint8_t Ds3GestureBridgeStart[], Ds3GestureBridgeControl[], Ds3GestureBridgeEnd[];
unsigned Ds3GestureUnlockStart(const GestureRequest* request);
}

template<class T> std::uintptr_t address(T* value) {
    return reinterpret_cast<std::uintptr_t>(value);
}

template<class T> void put(auto& memory, std::size_t offset, T value) {
    std::memcpy(memory.data() + offset, &value, sizeof(value));
}

template<class T> T read(const auto& memory, std::size_t offset) {
    T value{};
    std::memcpy(&value, memory.data() + offset, sizeof(value));
    return value;
}

// Record order, verified against the original gesture metadata and starting gestures.
constexpr std::array<unsigned, gesture_count> native_ids{
    27, 24, 25, 33, 22, 46, 28, 50, 48, 35, 36, 38, 34, 23, 37, 32, 30,
    41, 26, 52, 53, 40, 31, 56, 39, 47, 49, 29, 55, 54, 44, 45, 51,
};
constexpr std::array<unsigned, gesture_count> popup_ids{
    9001, 9008, 9009, 9006, 9000, 9025, 9015, 9029, 9027, 9004, 9016, 9018, 9002, 9007, 9017, 9003, 9013,
    9021, 9005, 9031, 9032, 9020, 9014, 9035, 9019, 9026, 9028, 9012, 9034, 9033, 9023, 9024, 9030,
};
constexpr std::array starting_records{1u, 2u, 3u, 4u, 10u, 11u, 16u};
constexpr unsigned flag_base = 6028;
constexpr unsigned record_id = 33;
constexpr unsigned native_id = native_ids[record_id - 1];
constexpr unsigned popup_id = popup_ids[record_id - 1];
constexpr unsigned gesture_flag = flag_base + native_id;

constexpr auto make_sync_flags() {
    std::array<std::uint32_t, gesture_count> flags{};
    for (unsigned id = 1; id <= native_ids.size(); ++id) {
        if (std::ranges::find(starting_records, id) == starting_records.end())
            flags[id - 1] = flag_base + native_ids[id - 1];
    }
    return flags;
}

constexpr auto sync_flags = make_sync_flags();
static_assert(std::ranges::count_if(sync_flags, [](auto flag) { return flag != 0; }) == 26);

constexpr GestureReward reward(unsigned id) {
    return {id, native_ids[id - 1], popup_ids[id - 1], sync_flags[id - 1]};
}

constexpr unsigned record_offset(unsigned id) { return 0x10 + (id - 1) * 4; }

bool unlock(std::uintptr_t gesture_data, unsigned id);
bool read_flag(std::uintptr_t manager, unsigned flag, unsigned mode);
void write_flag(std::uintptr_t manager, unsigned flag, bool value, unsigned mode);
void show_popup(std::uintptr_t manager, unsigned type, unsigned id, unsigned quantity, std::uint8_t flag);
DWORD WINAPI notice_clock();

struct Calls {
    unsigned unlocks{}, popups{}, writes{};
    bool operator==(const Calls&) const = default;
};

constexpr std::uint32_t bridge_waiting = 1, bridge_running = 2, bridge_done = 3, bridge_canceled = 4;

struct Fixture {
    std::array<std::uint8_t, 0x88> world{};
    std::array<std::uint8_t, 0x60> data{};
    std::array<std::uint8_t, 0x28> settings{};
    std::array<std::uint8_t, 0xb20> manager{};
    std::array<std::uint8_t, 0x1f98> player{};
    std::array<std::uint8_t, 0x7c0> attributes{};
    std::array<std::uint8_t, 0x20> modules{};
    std::array<std::uint8_t, 0xdc> stats{};
    std::array<std::uint8_t, 0xb4> gestures{};
    std::array<std::uint8_t, 0x18> popup{};
    std::array<std::uint8_t, 0x18> popup_node{};
    std::array<std::uint8_t, 0x230> flags{};
    std::array<std::uint8_t, 0x68> flag_table{};
    std::array<std::uint8_t, 0x20> flag_buffer{};
    std::array<bool, gesture_achievement_event - flag_base + 1> event_flags{};
    std::array<std::array<std::uint32_t, 4>, gesture_count + 1> native_map{};
    std::uintptr_t world_pointer = address(world.data());
    std::uintptr_t data_pointer = address(data.data());
    std::uintptr_t manager_pointer = address(manager.data());
    std::uintptr_t popup_pointer = address(popup.data());
    std::uintptr_t flags_pointer = address(flags.data());
    std::uintptr_t flags_root = address(flag_table.data());
    std::uint32_t loading{};
    Calls calls;
    unsigned blocked_flag{};
    unsigned achievement_reads{};
    unsigned popup_slots{};
    unsigned announcements{};
    std::array<unsigned, gesture_count> announced{};
    unsigned pending_popups{};
    std::array<unsigned, 8> pending_ids{};
    unsigned recycled_popups{};
    std::array<unsigned, gesture_count> recycled_ids{};
    std::uint32_t tick_ms{};
    unsigned clock_reads{};
    bool fail_unlock{};
    bool wrong_arguments{};
    const std::uint32_t* dispatch_phase{};
    GestureRequest request{
        address(&world_pointer), address(&data_pointer), address(&manager_pointer), address(&loading),
        address(player.data()), address(attributes.data()), address(gestures.data()), 0x123400,
        address(unlock), address(native_map.data()), record_id, native_id,
        address(&popup_pointer), popup_pointer, address(show_popup),
        address(&flags_pointer), flags_pointer, address(read_flag), address(write_flag),
        popup_id, gesture_flag, sync_flags, 0,
    };

    Fixture() {
        put(world, 0x80, request.player);
        put(data, 0x10, request.attributes);
        put(data, 0x58, address(settings.data()));
        settings[0x20] = 1;
        put(player, 0x1f90, address(modules.data()));
        put(modules, 0x18, address(stats.data()));
        put(stats, 0xd8, 100);
        put(attributes, 0x7b8, request.gesture_data);
        put(gestures, 0, request.gesture_vtable);
        for (unsigned id = 1; id <= native_ids.size(); ++id) {
            native_map[id][2] = native_ids[id - 1];
            set_record(id, std::ranges::find(starting_records, id) != starting_records.end());
        }
        make_popup_available(true);
        flags[0x228] = 1;
        put(flags, 0x218, address(&flags_root));
        put(flag_table, 0x60, address(flag_buffer.data()));
    }

    bool callback_is_running() const {
        return !dispatch_phase || *dispatch_phase == bridge_running;
    }

    void set_record(unsigned id, bool unlocked) {
        put(gestures, record_offset(id), 0x7e0000u | (id << 1) | static_cast<unsigned>(unlocked));
    }

    bool learned(unsigned id) const {
        return (read<std::uint32_t>(gestures, record_offset(id)) & 1u) != 0;
    }

    void prepare_sync() {
        request.id = 0;
        request.native_id = 0;
        request.popup_id = 0;
        request.flag = 0;
        for (unsigned id = 1; id <= gesture_count; ++id) set_record(id, true);
        make_popup_available(false);
    }

    void make_popup_available(bool available) {
        fill_popup_slots(available ? 1u : 0u);
    }

    void fill_popup_slots(unsigned available) {
        popup_slots = available;
        put(popup, 0x10, available ? address(popup_node.data()) : std::uintptr_t{});
    }

    void set_pending_popups(unsigned count) {
        pending_popups = count;
        put(popup, 0x08, count ? address(popup_node.data()) : std::uintptr_t{});
    }

    bool all_expected_flags_set() const {
        return std::ranges::all_of(native_ids, [&](unsigned id) {
            const auto flag = flag_base + id;
            return event_flags[flag - flag_base] ==
                   (std::ranges::find(sync_flags, flag) != sync_flags.end());
        });
    }
};

Fixture* current{};

DWORD WINAPI notice_clock() {
    ++current->clock_reads;
    if (!current->callback_is_running()) current->wrong_arguments = true;
    return current->tick_ms;
}

bool unlock(std::uintptr_t gesture_data, unsigned id) {
    ++current->calls.unlocks;
    const auto gesture = std::ranges::find(native_ids, id);
    if (!current->callback_is_running() || gesture_data != current->request.gesture_data || gesture == native_ids.end()) {
        current->wrong_arguments = true;
        return false;
    }
    if (current->fail_unlock) return false;
    current->set_record(static_cast<unsigned>(gesture - native_ids.begin() + 1), true);
    return true;
}

bool read_flag(std::uintptr_t manager, unsigned flag, unsigned mode) {
    if (!current->callback_is_running() || manager != current->request.expected_flags || mode != 0 || !flag ||
        (flag != gesture_achievement_event && std::ranges::find(sync_flags, flag) == sync_flags.end())) {
        current->wrong_arguments = true;
        return false;
    }
    if (flag == gesture_achievement_event) ++current->achievement_reads;
    return current->event_flags[flag - flag_base];
}

void write_flag(std::uintptr_t manager, unsigned flag, bool value, unsigned mode) {
    ++current->calls.writes;
    if (!current->callback_is_running() || manager != current->request.expected_flags || !value || mode != 0 || !flag ||
        std::ranges::find(sync_flags, flag) == sync_flags.end()) {
        current->wrong_arguments = true;
        return;
    }
    if (flag != current->blocked_flag) current->event_flags[flag - flag_base] = true;
}

void show_popup(std::uintptr_t manager, unsigned type, unsigned id, unsigned quantity, std::uint8_t flag) {
    ++current->calls.popups;
    const auto gesture = std::ranges::find(popup_ids, id);
    if (!current->callback_is_running() || manager != current->request.expected_popup || type != 0x40000000u ||
        gesture == popup_ids.end() || quantity != 1 || flag != 0 ||
        (!current->popup_slots && !current->pending_popups) ||
        (current->popup_slots && current->pending_popups == current->pending_ids.size()) ||
        current->announcements >= current->announced.size()) {
        current->wrong_arguments = true;
        return;
    }
    if (!current->learned(static_cast<unsigned>(gesture - popup_ids.begin() + 1))) current->wrong_arguments = true;
    current->announced[current->announcements++] = id;
    if (current->popup_slots) {
        current->fill_popup_slots(current->popup_slots - 1);
        current->set_pending_popups(current->pending_popups + 1);
    } else {
        current->recycled_ids[current->recycled_popups++] = current->pending_ids[current->pending_popups - 1];
    }
    const auto pending_end = current->pending_ids.begin() + current->pending_popups;
    std::move_backward(current->pending_ids.begin(), pending_end - 1, pending_end);
    current->pending_ids[0] = id;
}

struct BridgeTrace {
    std::uint32_t stack_matches{}, continuations{};
    std::array<std::byte, 0xf0> unused{};
    std::uint64_t inventory_pending{};
};
static_assert(offsetof(BridgeTrace, continuations) == 4 && offsetof(BridgeTrace, inventory_pending) == 0xf8);

constexpr std::uint32_t continuation_result = 0x65ad172b;

class LocalBridge {
public:
    LocalBridge() = default;
    LocalBridge(const LocalBridge&) = delete;
    LocalBridge& operator=(const LocalBridge&) = delete;

    ~LocalBridge() {
        if (entry_) VirtualFree(entry_, 0, MEM_RELEASE);
    }

    bool install(GestureDispatchControl& control) {
        // The first two operations and final unwind match the inventory routine.
        // Between them, the fixture logs through the RCX passed to the original call.
        constexpr std::uint8_t continuation[]{
            0x49, 0xc7, 0x43, 0xb8, 0xfe, 0xff, 0xff, 0xff, // mov qword ptr [r11-48h], -2
            0x49, 0x89, 0x5b, 0x18,                         // mov [r11+18h], rbx
            0x48, 0x8d, 0x44, 0x24, 0x78,                   // lea rax, [rsp+78h]
            0x4c, 0x39, 0xd8,                               // cmp rax, r11
            0x0f, 0x94, 0xc0,                               // sete al
            0x0f, 0xb6, 0xc0,                               // movzx eax, al
            0x89, 0x01,                                     // mov [rcx], eax
            0xff, 0x41, 0x04,                               // inc dword ptr [rcx+4]
            0xb8, 0x2b, 0x17, 0xad, 0x65,                   // mov eax, continuation_result
            0x48, 0x8b, 0x9c, 0x24, 0x90, 0x00, 0x00, 0x00, // mov rbx, [rsp+90h]
            0x48, 0x83, 0xc4, 0x50,                         // add rsp, 50h
            0x41, 0x5f, 0x41, 0x5e, 0x5f, 0x5e, 0x5d,     // pop r15, r14, rdi, rsi, rbp
            0xc3,                                           // ret
        };
        const auto start = address(Ds3GestureBridgeStart);
        const auto end = address(Ds3GestureBridgeEnd);
        const auto slots = address(Ds3GestureBridgeControl);
        if (end <= start || end - start > 2048 || slots < start || slots > end ||
            end - slots != 2 * sizeof(std::uintptr_t)) return false;
        const auto size = end - start;
        const auto allocation_size = size + sizeof(continuation);
        entry_ = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, allocation_size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        if (!entry_) return false;

        std::memcpy(entry_, Ds3GestureBridgeStart, size);
        std::memcpy(entry_ + size, continuation, sizeof(continuation));
        const std::array pointers{address(&control), address(entry_ + size)};
        std::memcpy(entry_ + (slots - start), pointers.data(), sizeof(pointers));
        DWORD previous{};
        return VirtualProtect(entry_, allocation_size, PAGE_EXECUTE_READ, &previous) &&
               FlushInstructionCache(GetCurrentProcess(), entry_, allocation_size);
    }

    std::uint32_t invoke(BridgeTrace& trace) const {
        using Entry = std::uint32_t (*)(BridgeTrace*);
        return reinterpret_cast<Entry>(entry_)(&trace);
    }

private:
    std::uint8_t* entry_{};
};

} // namespace

int main() {
    int failures{};
    const auto expect = [&](bool passed, const char* reason) {
        if (passed) return;
        std::fprintf(stderr, "%s\n", reason);
        ++failures;
    };
    const auto run = [](Fixture& fixture) {
        current = &fixture;
        fixture.calls = {};
        fixture.wrong_arguments = false;
        fixture.achievement_reads = 0;
        return Ds3GestureUnlockStart(&fixture.request);
    };
    const auto check = [&](Fixture& fixture, unsigned code, Calls calls, const char* reason) {
        const auto actual = run(fixture);
        if (actual == code && fixture.calls == calls && !fixture.wrong_arguments) return;
        std::fprintf(stderr, "%s (result=%u, unlocks=%u, popups=%u, flag writes=%u, bad arguments=%d)\n",
                     reason, actual, fixture.calls.unlocks, fixture.calls.popups,
                     fixture.calls.writes, fixture.wrong_arguments);
        ++failures;
    };

    Fixture fixture;
    fixture.loading = 1;
    check(fixture, 0, {}, "Unlock refuses during load");
    fixture.loading = 0;
    fixture.manager[0xb1c] = 1;
    check(fixture, 0, {}, "Unlock refuses online session");
    fixture.manager[0xb1c] = 0;
    fixture.settings[0x20] = 0;
    check(fixture, 0, {}, "Unlock refuses unverified launch mode");
    fixture.settings[0x20] = 1;
    put(fixture.stats, 0xd8, 0);
    check(fixture, 0, {}, "Unlock refuses dead actor");
    put(fixture.stats, 0xd8, 50);
    put(fixture.world, 0x80, std::uintptr_t{});
    check(fixture, 0, {}, "Unlock refuses changed actor");
    put(fixture.world, 0x80, fixture.request.player);
    put(fixture.data, 0x10, std::uintptr_t{});
    check(fixture, 0, {}, "Unlock refuses changed character data");
    put(fixture.data, 0x10, fixture.request.attributes);
    put(fixture.attributes, 0x7b8, std::uintptr_t{});
    check(fixture, 0, {}, "Unlock refuses changed gesture data");
    put(fixture.attributes, 0x7b8, fixture.request.gesture_data);
    put(fixture.gestures, 0, std::uintptr_t{});
    check(fixture, 0, {}, "Unlock refuses mismatched vtable");
    put(fixture.gestures, 0, fixture.request.gesture_vtable);
    put(fixture.gestures, record_offset(record_id), 0xffff0000u | (record_id << 1));
    check(fixture, 0, {}, "Unlock refuses invalid record sentinel");
    put(fixture.gestures, record_offset(record_id), (record_id - 1) << 1);
    check(fixture, 0, {}, "Unlock refuses mismatched record ID");
    fixture.set_record(record_id, false);
    fixture.request.id = 34;
    check(fixture, 0, {}, "Unlock refuses hidden gestures");
    fixture.request.id = record_id;
    fixture.native_map[record_id][2] = native_id + 1;
    check(fixture, 0, {}, "Unlock refuses changed native mapping");
    fixture.native_map[record_id][2] = native_id;

    fixture.flags_pointer = 0;
    check(fixture, 0, {}, "Unlock refuses changed event flag manager");
    fixture.flags_pointer = fixture.request.expected_flags;
    fixture.flags[0x228] = 0;
    check(fixture, 0, {}, "Unlock refuses an unready event flag manager");
    fixture.flags[0x228] = 1;
    put(fixture.flags, 0x218, std::uintptr_t{});
    check(fixture, 0, {}, "Unlock refuses a null event flag root");
    put(fixture.flags, 0x218, address(&fixture.flags_root));
    fixture.flags_root = 0;
    check(fixture, 0, {}, "Unlock refuses a null event flag table");
    fixture.flags_root = address(fixture.flag_table.data());
    put(fixture.flag_table, 0x60, std::uintptr_t{});
    check(fixture, 0, {}, "Unlock refuses a null event flag buffer");
    put(fixture.flag_table, 0x60, address(fixture.flag_buffer.data()));
    fixture.popup_pointer = 0;
    check(fixture, 0, {}, "Unlock refuses changed popup manager");
    fixture.popup_pointer = fixture.request.expected_popup;
    fixture.make_popup_available(false);
    fixture.set_pending_popups(1);
    check(fixture, 4, {}, "A full popup queue can be retried without mutating the gesture or flag");
    expect(!fixture.learned(record_id) && !fixture.event_flags[gesture_flag - flag_base], "Retry leaves the reward unclaimed");
    fixture.set_pending_popups(0);
    fixture.make_popup_available(true);
    fixture.fail_unlock = true;
    check(fixture, 0, {1, 0, 0}, "A rejected native unlock has no popup and no event flag");
    fixture.fail_unlock = false;
    check(fixture, 1, {1, 1, 1}, "Unlock grants one gesture, its event flag, and the native popup");
    expect(fixture.learned(record_id) && fixture.event_flags[gesture_flag - flag_base], "Unlock was learned and its flag stored");
    fixture.make_popup_available(false);
    check(fixture, 2, {}, "Repeating a completed unlock does not grant, announce or set a flag again");

    Fixture unreconciled;
    unreconciled.blocked_flag = gesture_flag;
    const auto partial = run(unreconciled);
    expect(partial == 5 && unreconciled.calls == Calls{1, 1, 1} &&
               !unreconciled.wrong_arguments && unreconciled.learned(record_id) &&
               !unreconciled.event_flags[gesture_flag - flag_base],
           "A write not confirmed by readback reports a learned gesture with its flag still unreconciled");

    Fixture sync;
    sync.prepare_sync();
    put(sync.gestures, record_offset(16), 0xffff0000u | (16u << 1) | 1u);
    check(sync, 0, {}, "Sync validates even a starting gesture before writing any flags");
    sync.set_record(16, true);
    sync.set_record(32, false);
    check(sync, 0, {}, "Sync refuses while any gesture is unlearned");
    sync.set_record(32, true);
    put(sync.flag_table, 0x60, std::uintptr_t{});
    check(sync, 0, {}, "Sync refuses a null event flag buffer");
    put(sync.flag_table, 0x60, address(sync.flag_buffer.data()));
    sync.event_flags[gesture_achievement_event - flag_base] = true;
    check(sync, 2, {}, "Sync leaves an already completed achievement event alone");
    expect(sync.achievement_reads > 0, "Sync reads the native completion event");
    sync.event_flags[gesture_achievement_event - flag_base] = false;
    sync.blocked_flag = flag_base + native_ids[4];
    check(sync, 0, {0, 0, 1}, "Sync reports failure when it cannot confirm an acquired-gesture flag");
    sync.blocked_flag = 0;
    check(sync, 1, {0, 0, 26}, "Sync writes only the 26 acquired-gesture flags, with no popup or unlock");
    expect(sync.achievement_reads > 0 && sync.all_expected_flags_set() &&
               !sync.event_flags[gesture_achievement_event - flag_base],
           "Sync preserves all starting flags and leaves achievement completion to the game");
    check(sync, 1, {}, "Repeating a verified sync does not rewrite matching flags");

    Fixture invalid_mode;
    invalid_mode.request.popup_mode = 2;
    check(invalid_mode, 0, {}, "An unrecognized acquisition mode cannot modify a gesture");

    // This allocation and every callback stay in this test executable's own process.
    Fixture dispatched;
    constexpr std::uint32_t no_result = 0x2b86f41c;
    GestureDispatchControl control{};
    control.phase = bridge_canceled;
    control.result = no_result;
    control.request = dispatched.request;
    dispatched.dispatch_phase = &control.phase;
    BridgeTrace trace;
    LocalBridge bridge;
    const bool installed = bridge.install(control);
    expect(installed, "The linked bridge copies and relocates into a local executable page");
    if (installed) {
        const auto tick = [&](Fixture& sample, std::uint32_t phase, std::uint32_t result, Calls calls, const char* reason) {
            current = &sample;
            sample.calls = {};
            sample.wrong_arguments = false;
            const auto continuations = trace.continuations;
            trace.stack_matches = 0;
            const auto returned = bridge.invoke(trace);
            expect(returned == continuation_result && trace.stack_matches == 1 &&
                       trace.continuations == continuations + 1 && control.phase == phase &&
                       control.result == result && sample.calls == calls && !sample.wrong_arguments,
                   reason);
        };
        tick(dispatched, bridge_canceled, no_result, {}, "Canceled bridge returns through the original stack without invoking callbacks");
        control.phase = bridge_running;
        tick(dispatched, bridge_running, no_result, {}, "An already running bridge does not claim the request again");
        control.phase = bridge_waiting;
        dispatched.make_popup_available(false);
        tick(dispatched, bridge_waiting, 4, {}, "A saturated queue posts retry, which leaves the legacy bridge waiting");
        expect(!dispatched.learned(record_id), "Bridge retry leaves the gesture unlearned");

        dispatched.make_popup_available(true);
        tick(dispatched, bridge_done, 1, {1, 1, 1}, "Relocated bridge claims, publishes and completes a native request once");
        expect(dispatched.learned(record_id) && dispatched.event_flags[gesture_flag - flag_base],
               "Completed bridge stores the gesture and its flag through the mocked native ABI");
        tick(dispatched, bridge_done, 1, {}, "A subsequent native tick still resumes but does not duplicate the completed request");

        control.phase = bridge_waiting;
        dispatched.loading = 1;
        tick(dispatched, bridge_done, 0, {}, "An unavailable actor finishes with no changes and returns through the original stack");

        Fixture bulk;
        bulk.dispatch_phase = &control.phase;
        bulk.fill_popup_slots(0);
        bulk.blocked_flag = gesture_flag;
        control = {};
        control.phase = bridge_waiting;
        control.request = bulk.request;
        control.notice_clock = address(notice_clock);
        for (unsigned id = 1; id <= gesture_count; ++id) {
            if (sync_flags[id - 1]) control.rewards[control.count++] = reward(id);
        }
        control.rewards[control.count++] = reward(1);
        bulk.tick_ms = 0xffffffd8u;
        tick(bulk, bridge_waiting, 0, {}, "A manager with neither head available retries before learning anything");
        expect(control.popup_index == 0 && !control.notice_timer_started && !bulk.learned(control.rewards[0].id),
               "An unavailable native pool leaves the row and its timer untouched");
        constexpr std::array<unsigned, 8> existing_popups{118, 117, 116, 115, 114, 113, 112, 111};
        bulk.pending_ids = existing_popups;
        bulk.set_pending_popups(static_cast<unsigned>(existing_popups.size()));
        const auto reads = bulk.clock_reads;
        trace.inventory_pending = 1;
        tick(bulk, bridge_waiting, 0, {}, "Pending ordinary acquisitions retain priority over gesture unlocks");
        expect(control.popup_index == 0 && bulk.pending_ids == existing_popups && bulk.clock_reads == reads,
               "A staged ordinary reward prevents any gesture pool activity");
        trace.inventory_pending = 0;

        tick(bulk, bridge_waiting, 1, {1, 1, 1}, "A full stock pool recycles its oldest entry for exactly one new gesture");
        expect(control.popup_index == 1 && control.outcomes[0] == 1 && control.notice_timer_started &&
                   control.last_notice_ms == bulk.tick_ms && bulk.announcements == 1 && bulk.recycled_ids[0] == 111 &&
                   bulk.learned(control.rewards[0].id) && !bulk.learned(control.rewards[1].id),
               "The first tick learns and announces only the first gesture");
        tick(bulk, bridge_waiting, 1, {}, "A second flush in the same game tick cannot learn another gesture");
        bulk.tick_ms += 79;
        tick(bulk, bridge_waiting, 1, {}, "The rollover-aware clock holds the second reward until 80 ms");
        expect(control.popup_index == 1 && control.outcomes[1] == 0 && !bulk.learned(control.rewards[1].id),
               "A waiting gesture has no outcome or learned bit");
        ++bulk.tick_ms;
        for (unsigned index = 1; index < 26; ++index) {
            tick(bulk, bridge_waiting, 1, {1, 1, 1}, "Each elapsed interval learns and announces exactly one gesture");
            expect(control.popup_index == index + 1 && bulk.announcements == index + 1 &&
                       bulk.learned(control.rewards[index].id) &&
                       (index == 25 || !bulk.learned(control.rewards[index + 1].id)),
                   "Each tick advances the cursor and only the matching learned bit");
            bulk.tick_ms += 80;
        }
        tick(bulk, bridge_done, 1, {}, "A duplicate advances the cursor without playing a notice or writing a flag");
        bool learned_all = true;
        for (unsigned id = 1; id <= gesture_count; ++id) learned_all &= bulk.learned(id);
        expect(learned_all && control.popup_index == control.count && control.outcomes[24] == 1 &&
                   control.outcomes[25] == 5 && control.outcomes[26] == 2 && bulk.announcements == 26 &&
                   bulk.recycled_popups == 26 && bulk.pending_popups == 8 && bulk.popup_slots == 0,
               "All 26 new rewards finish without confirmation and preserve the flag and duplicate outcomes");
        for (unsigned i = 0; i < bulk.announcements; ++i) {
            expect(bulk.announced[i] == control.rewards[i].popup_id, "Each native notification has the correct ID and order");
            const auto oldest = i < existing_popups.size()
                ? existing_popups[existing_popups.size() - 1 - i] : bulk.announced[i - existing_popups.size()];
            expect(bulk.recycled_ids[i] == oldest, "A full stock pool reuses its pending tail");
        }
        for (unsigned i = 0; i < bulk.pending_ids.size(); ++i)
            expect(bulk.pending_ids[i] == bulk.announced[bulk.announcements - 1 - i],
                   "The pending pool retains the newest eight notices in native order");
        tick(bulk, bridge_done, 1, {}, "Completion cannot replay an unlock or its notice on a following tick");

        Fixture actor_changed;
        actor_changed.dispatch_phase = &control.phase;
        control = {};
        control.phase = bridge_waiting;
        control.request = actor_changed.request;
        control.notice_clock = address(notice_clock);
        control.rewards[0] = reward(record_id);
        control.rewards[1] = reward(record_id - 1);
        control.count = 2;
        tick(actor_changed, bridge_waiting, 1, {1, 1, 1}, "A normal free node holds the first paired reward");
        actor_changed.set_pending_popups(0);
        actor_changed.tick_ms = 80;
        tick(actor_changed, bridge_waiting, 1, {}, "A later missing pool does not apply or advance a new row");
        expect(control.popup_index == 1 && control.last_notice_ms == 0 && !actor_changed.learned(record_id - 1),
               "A retry leaves prior progress and the elapsed timer intact");
        actor_changed.make_popup_available(true);
        tick(actor_changed, bridge_done, 1, {1, 1, 1}, "The same row retries immediately when a free node returns");

        Fixture owner_lost;
        owner_lost.dispatch_phase = &control.phase;
        control = {};
        control.phase = bridge_waiting;
        control.request = owner_lost.request;
        control.notice_clock = address(notice_clock);
        control.rewards[0] = reward(record_id);
        control.rewards[1] = reward(record_id - 1);
        control.count = 2;
        tick(owner_lost, bridge_waiting, 1, {1, 1, 1}, "The first receipt is stable before checking a changed owner");
        owner_lost.tick_ms = 80;
        put(owner_lost.world, 0x80, std::uintptr_t{});
        tick(owner_lost, bridge_canceled, 1, {}, "An actor change cancels the rest of the batch");
        expect(control.popup_index == 1 && control.outcomes[0] == 1 && control.outcomes[1] == 0 &&
                   owner_lost.learned(record_id) && !owner_lost.learned(record_id - 1),
               "Cancellation preserves the first receipt and leaves the next gesture untouched");
        put(owner_lost.world, 0x80, owner_lost.request.player);
        tick(owner_lost, bridge_canceled, 1, {}, "Restoring the actor cannot replay a canceled batch");

        control = {};
        control.phase = bridge_waiting;
        control.request = owner_lost.request;
        control.notice_clock = address(notice_clock);
        control.rewards[0] = reward(record_id - 1);
        control.count = 1;
        owner_lost.loading = 1;
        tick(owner_lost, bridge_canceled, 0, {}, "Owner loss before the first unlock has no receipt");
        owner_lost.loading = 0;
        control.phase = bridge_waiting;
        control.notice_clock = 0;
        tick(owner_lost, bridge_canceled, 0, {}, "A missing pacing clock cancels without making any changes");
    }

    if (!failures) std::puts("Gesture dispatch, paced stock acquisition and achievement flags passed.");
    return failures ? 1 : 0;
}
