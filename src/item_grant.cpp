#include "item_grant.hpp"
#include "code_patch.hpp"
#include "gesture_unlock.hpp"
#include "inventory_sale.hpp"
#include "item_timing.hpp"
#include "process.hpp"
#include "profile.hpp"

#include <algorithm>
#include <array>
#include <bitset>
#include <cstddef>
#include <map>
#include <mutex>
#include <set>
#include <utility>
#include <vector>

namespace ds3 {
namespace {

constexpr std::array<std::uint8_t, 16> inventory_prologue{
    0x4C, 0x89, 0x44, 0x24, 0x18, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57,
};
constexpr std::array<std::uint8_t, 16> addable_quantity_prologue{
    0x40, 0x53, 0x57, 0x48, 0x83, 0xEC, 0x38, 0x48, 0xC7, 0x44, 0x24, 0x20, 0xFE, 0xFF, 0xFF, 0xFF,
};
constexpr std::size_t parameters_offset = 0x100;
constexpr DWORD grant_wait_ms = 1500;
constexpr DWORD context_changed = MAXDWORD;
constexpr std::uintptr_t storage_inventory_offset = 0x7b0;
constexpr std::uint32_t inventory_entry_limit = 8192;
constexpr int inventory_quantity_limit = 999999;

struct InventoryHeader {
    std::array<std::byte, 0x24> reserved0;
    std::uint32_t split;
    std::array<std::byte, 0x20> reserved1;
    std::uintptr_t second_bank;
    std::array<std::byte, 8> reserved2;
    std::uintptr_t first_bank;
    std::array<std::byte, 0x28> reserved3;
    std::uint32_t last_index;
};

static_assert(offsetof(InventoryHeader, split) == 0x24);
static_assert(offsetof(InventoryHeader, second_bank) == 0x48);
static_assert(offsetof(InventoryHeader, first_bank) == 0x58);
static_assert(offsetof(InventoryHeader, last_index) == 0x88);
static_assert(sizeof(InventoryEntry) == 0x10 && offsetof(InventoryEntry, item_id) == 4 &&
              offsetof(InventoryEntry, quantity) == 8);

struct InventoryLayout {
    std::uintptr_t first_bank;
    std::uintptr_t second_bank;
    std::uint32_t first_count;
    std::uint32_t second_count;
    bool operator==(const InventoryLayout&) const = default;
};

struct InventoryBatch {
    std::uint32_t count;
    std::uint32_t item_id;
    std::int32_t quantity;
    std::int32_t durability;
};

struct GrantParameters {
    std::uintptr_t manager_slot;
    std::uintptr_t expected_manager;
    std::uintptr_t inventory_function;
    std::uintptr_t addable_quantity_function;
    InventoryBatch batch;
    std::uintptr_t world_slot;
    std::uintptr_t expected_player;
    std::uintptr_t game_data_slot;
    std::uintptr_t expected_attributes;
    std::uintptr_t game_manager_slot;
};

static_assert(sizeof(std::uintptr_t) == 8);
static_assert(sizeof(InventoryBatch) == 0x10);
static_assert(offsetof(InventoryBatch, item_id) == 0x04 && offsetof(InventoryBatch, quantity) == 0x08);
static_assert(offsetof(GrantParameters, expected_manager) == 0x08);
static_assert(offsetof(GrantParameters, inventory_function) == 0x10);
static_assert(offsetof(GrantParameters, addable_quantity_function) == 0x18);
static_assert(offsetof(GrantParameters, batch) == 0x20);
static_assert(offsetof(GrantParameters, world_slot) == 0x30);
static_assert(offsetof(GrantParameters, expected_player) == 0x38);
static_assert(offsetof(GrantParameters, game_data_slot) == 0x40);
static_assert(offsetof(GrantParameters, expected_attributes) == 0x48);
static_assert(offsetof(GrantParameters, game_manager_slot) == 0x50);

// Windows x64 worker. Its stack contains 32 bytes of shadow space, a writable
// batch, and a separate 16-byte game out parameter. Returns the submitted
// quantity, zero for no capacity, or UINT32_MAX when the context changed.
constexpr std::array<std::uint8_t, 212> grant_worker{
    0x53,                                      // push rbx
    0x48, 0x83, 0xEC, 0x50,                    // sub rsp, 0x50
    0x48, 0x89, 0xCB,                          // mov rbx, rcx
    0xE8, 0x64, 0x00, 0x00, 0x00,              // call actor_matches
    0x48, 0x85, 0xC9,                          // test rcx, rcx
    0x74, 0x54,                                // jz changed
    0xF3, 0x0F, 0x6F, 0x43, 0x20,              // movdqu xmm0, [rbx+0x20]
    0xF3, 0x0F, 0x7F, 0x44, 0x24, 0x20,        // movdqu [rsp+0x20], xmm0
    0x48, 0x8B, 0x43, 0x18,                    // mov rax, [rbx+0x18]
    0x48, 0x85, 0xC0,                          // test rax, rax
    0x74, 0x15,                                // jz submit
    0x48, 0x8D, 0x4C, 0x24, 0x24,              // lea rcx, [rsp+0x24]
    0xFF, 0xD0,                                // call rax
    0x85, 0xC0,                                // test eax, eax
    0x7E, 0x31,                                // jle full
    0x3B, 0x44, 0x24, 0x28,                    // cmp eax, [rsp+0x28]
    0x7D, 0x04,                                // jge submit
    0x89, 0x44, 0x24, 0x28,                    // mov [rsp+0x28], eax
    // submit
    0xE8, 0x31, 0x00, 0x00, 0x00,              // call actor_matches
    0x48, 0x85, 0xC9,                          // test rcx, rcx
    0x74, 0x21,                                // jz changed
    0x48, 0x8D, 0x54, 0x24, 0x20,              // lea rdx, [rsp+0x20]
    0x4C, 0x8D, 0x44, 0x24, 0x30,              // lea r8, [rsp+0x30]
    0x66, 0x0F, 0xEF, 0xC0,                    // pxor xmm0, xmm0
    0xF3, 0x0F, 0x7F, 0x44, 0x24, 0x30,        // movdqu [rsp+0x30], xmm0
    0xFF, 0x53, 0x10,                          // call qword ptr [rbx+0x10]
    0x8B, 0x44, 0x24, 0x28,                    // mov eax, [rsp+0x28]
    0xEB, 0x09,                                // jmp done
    // full
    0x31, 0xC0,                                // xor eax, eax
    0xEB, 0x05,                                // jmp done
    // changed
    0xB8, 0xFF, 0xFF, 0xFF, 0xFF,              // mov eax, -1
    // done
    0x48, 0x83, 0xC4, 0x50,                    // add rsp, 0x50
    0x5B,                                      // pop rbx
    0xC3,                                      // ret
    // actor_matches
    0x48, 0x8B, 0x43, 0x30,                    // mov rax, [rbx+0x30]
    0x48, 0x8B, 0x00,                          // mov rax, [rax]
    0x48, 0x85, 0xC0,                          // test rax, rax
    0x74, 0x54,                                // jz mismatch
    0x48, 0x8B, 0x53, 0x38,                    // mov rdx, [rbx+0x38]
    0x48, 0x39, 0x90, 0x80, 0x00, 0x00, 0x00,  // cmp [rax+0x80], rdx
    0x75, 0x47,                                // jne mismatch
    0x48, 0x8B, 0x43, 0x40,                    // mov rax, [rbx+0x40]
    0x48, 0x8B, 0x00,                          // mov rax, [rax]
    0x48, 0x85, 0xC0,                          // test rax, rax
    0x74, 0x3B,                                // jz mismatch
    0x48, 0x8B, 0x53, 0x48,                    // mov rdx, [rbx+0x48]
    0x48, 0x39, 0x50, 0x10,                    // cmp [rax+0x10], rdx
    0x75, 0x31,                                // jne mismatch
    0x48, 0x8B, 0x40, 0x58,                    // mov rax, [rax+0x58]
    0x48, 0x85, 0xC0,                          // test rax, rax
    0x74, 0x28,                                // jz mismatch
    0x80, 0x78, 0x20, 0x01,                    // cmp byte ptr [rax+0x20], 1
    0x75, 0x22,                                // jne mismatch
    0x48, 0x8B, 0x43, 0x50,                    // mov rax, [rbx+0x50]
    0x48, 0x8B, 0x00,                          // mov rax, [rax]
    0x48, 0x85, 0xC0,                          // test rax, rax
    0x74, 0x16,                                // jz mismatch
    0x80, 0xB8, 0x1C, 0x0B, 0x00, 0x00, 0x00,  // cmp byte ptr [rax+0xb1c], 0
    0x75, 0x0D,                                // jne mismatch
    0x48, 0x8B, 0x03,                          // mov rax, [rbx]
    0x48, 0x8B, 0x08,                          // mov rcx, [rax]
    0x48, 0x3B, 0x4B, 0x08,                    // cmp rcx, [rbx+8]
    0x75, 0x01,                                // jne mismatch
    0xC3,                                      // ret
    // mismatch
    0x31, 0xC9,                                // xor ecx, ecx
    0xC3,                                      // ret
};

static_assert(grant_worker.size() < parameters_offset);

struct PendingInventoryOperations {
    std::mutex mutex;
    std::set<DWORD> processes;
};

const std::shared_ptr<PendingInventoryOperations>& pending_inventory_operations() {
    static const auto registry = std::make_shared<PendingInventoryOperations>();
    return registry;
}

struct Invocation {
    Invocation(DWORD process_id, std::shared_ptr<PendingInventoryOperations> registry)
        : pid(process_id), pending(std::move(registry)) {}

    ~Invocation() {
        if (cleanup) CloseThreadpoolWait(cleanup);
        if (page && (!thread || WaitForSingleObject(thread, 0) == WAIT_OBJECT_0))
            VirtualFreeEx(process, page, 0, MEM_RELEASE);
        if (thread) CloseHandle(thread);
        if (process) CloseHandle(process);
        if (registered) {
            std::scoped_lock lock(pending->mutex);
            pending->processes.erase(pid);
        }
    }

    bool reserve() {
        std::scoped_lock lock(pending->mutex);
        registered = pending->processes.insert(pid).second;
        return registered;
    }

    static void CALLBACK on_completion(PTP_CALLBACK_INSTANCE, void* context, PTP_WAIT, TP_WAIT_RESULT) {
        delete static_cast<Invocation*>(context);
    }

    HANDLE process{};
    HANDLE thread{};
    PTP_WAIT cleanup{};
    std::uint8_t* page{};

private:
    DWORD pid;
    std::shared_ptr<PendingInventoryOperations> pending;
    bool registered{};
};

bool readable_address(std::uintptr_t address) {
    return address >= 0x10000 && address < 0x0000'8000'0000'0000;
}

bool valid_item_id(std::uint32_t item_id) {
    const auto category = item_id >> 28;
    return (category == 0 || category == 1 || category == 2 || category == 4) &&
           (item_id & 0x0fff'ffffu) != 0 && item_id != 0x4fff'ffffu;
}

std::optional<InventoryLayout> inventory_layout(const Process& process, std::uintptr_t inventory) {
    if (!readable_address(inventory)) return std::nullopt;
    const auto header = process.read<InventoryHeader>(inventory);
    if (!header || header->split > inventory_entry_limit) return std::nullopt;

    // The 1.15.2 index accessor (RVA 0x58e5c0) treats UINT32_MAX as empty and
    // routes logical indices below the split to the first bank.
    const std::uint32_t count = header->last_index == UINT32_MAX ? 0 : header->last_index + 1;
    if (count > inventory_entry_limit) return std::nullopt;
    const auto first_count = std::min(header->split, count);
    const auto second_count = count - first_count;
    const auto bank_valid = [](std::uintptr_t bank, std::uint32_t entries) {
        return !entries || (readable_address(bank) && !(bank % alignof(InventoryEntry)) &&
                            readable_address(bank + entries * sizeof(InventoryEntry) - 1));
    };
    if (!bank_valid(header->first_bank, first_count) || !bank_valid(header->second_bank, second_count))
        return std::nullopt;
    if (first_count && second_count &&
        header->first_bank < header->second_bank + second_count * sizeof(InventoryEntry) &&
        header->second_bank < header->first_bank + first_count * sizeof(InventoryEntry))
        return std::nullopt;
    return InventoryLayout{header->first_bank, header->second_bank, first_count, second_count};
}

std::optional<int> count_inventory_item(const Process& process, const InventoryLayout& layout,
                                        std::uint32_t item_id) {
    std::vector<InventoryEntry> entries;
    int total = 0;
    const bool stackable = item_accepts_quantity(item_id);
    const auto count_bank = [&](std::uintptr_t bank, std::uint32_t count) {
        if (!count) return true;
        entries.resize(count);
        if (!process.read_bytes(bank, entries.data(), entries.size() * sizeof(InventoryEntry))) return false;
        for (const auto& entry : entries) {
            if (!entry.handle || entry.item_id != item_id) continue;
            const auto amount = stackable ? entry.quantity : 1u;
            if (amount > static_cast<unsigned>(inventory_quantity_limit - total)) return false;
            total += static_cast<int>(amount);
        }
        return true;
    };
    if (!count_bank(layout.first_bank, layout.first_count) || !count_bank(layout.second_bank, layout.second_count))
        return std::nullopt;
    return total;
}

template<class T>
bool read(HANDLE process, std::uintptr_t address, T& value) {
    SIZE_T bytes{};
    return readable_address(address)
        && ReadProcessMemory(process, reinterpret_cast<const void*>(address), &value, sizeof(value), &bytes)
        && bytes == sizeof(value);
}

bool actor_matches(HANDLE process, const GrantParameters& request) {
    std::uintptr_t world{}, player{}, game_data{}, attributes{}, settings{}, game_manager{}, manager{};
    std::uint8_t launch_mode{}, online{};
    return read(process, request.world_slot, world) && readable_address(world) &&
           read(process, world + 0x80, player) && player == request.expected_player &&
           read(process, request.game_data_slot, game_data) && readable_address(game_data) &&
           read(process, game_data + 0x10, attributes) && attributes == request.expected_attributes &&
           read(process, game_data + 0x58, settings) && readable_address(settings) &&
           read(process, settings + 0x20, launch_mode) && launch_mode == 1 &&
           read(process, request.game_manager_slot, game_manager) && readable_address(game_manager) &&
           read(process, game_manager + 0xb1c, online) && online == 0 &&
           read(process, request.manager_slot, manager) && manager == request.expected_manager;
}

bool write(HANDLE process, void* address, const void* data, std::size_t size) {
    SIZE_T written{};
    return WriteProcessMemory(process, address, data, size, &written) && written == size;
}

// The same functions called by the 1.15.2 merchant's sale handler.
struct SaleEntryPoint {
    std::uintptr_t offset;
    std::array<std::uint8_t, 16> bytes;
};

constexpr SaleEntryPoint sale_slot{0x58e5c0, {
    0x40, 0x57, 0x48, 0x83, 0xec, 0x20, 0x8b, 0x81, 0x88, 0, 0, 0, 0x33, 0xff, 0xff, 0xc0}};
constexpr SaleEntryPoint sale_price{0x638600, {
    0x48, 0x89, 0x5c, 0x24, 8, 0x48, 0x89, 0x74, 0x24, 0x10, 0x48, 0x89, 0x7c, 0x24, 0x18, 0x55}};
constexpr SaleEntryPoint sale_allowed{0x63f130, {
    0x48, 0x89, 0x5c, 0x24, 8, 0x48, 0x89, 0x7c, 0x24, 0x10, 0x55, 0x48, 0x8b, 0xec, 0x48, 0x83}};
constexpr SaleEntryPoint sale_slot_status{0x586460, {
    0x40, 0x53, 0x55, 0x57, 0x48, 0x83, 0xec, 0x20, 0x41, 0x8b, 0xd8, 0x8b, 0xea, 0x48, 0x8b, 0xf9}};
constexpr SaleEntryPoint sale_adjust{0x5804b0, {
    0x48, 0x8b, 0xc4, 0x48, 0x89, 0x58, 0x10, 0x44, 0x88, 0x48, 0x20, 0x44, 0x89, 0x40, 0x18, 0x55}};
constexpr SaleEntryPoint sale_wallet{0x465ee0, {
    0x89, 0x54, 0x24, 0x10, 0xc7, 0x44, 0x24, 8, 0, 0, 0, 0, 0x85, 0xd2, 0x79, 0x0b}};

extern "C" {
extern const std::uint8_t Ds3InventorySaleStart[], Ds3InventorySaleEnd[];
extern const std::uint8_t Ds3GestureBridgeStart[], Ds3GestureBridgeControl[], Ds3GestureBridgeEnd[];
}

constexpr std::uintptr_t inventory_flush = 0x7c64d0;
constexpr std::array<std::uint8_t, 14> inventory_flush_entry{
    0x4c, 0x8b, 0xdc, 0x55, 0x56, 0x57, 0x41, 0x56, 0x41, 0x57, 0x48, 0x83, 0xec, 0x50,
};
constexpr std::uintptr_t inventory_flush_caller = 0x7c25d5;
constexpr std::array<std::uint8_t, 12> inventory_flush_call{
    0x49, 0x8b, 0xce, 0xe8, 0xf3, 0x3e, 0, 0, 0x49, 0x8b, 0x5e, 0x48,
};
constexpr std::uint32_t gesture_waiting = 1, gesture_running = 2, gesture_done = 3, gesture_canceled = 4;
constexpr ULONGLONG gesture_dispatch_timeout_ms = 10000;
constexpr DWORD single_gesture_wait_ms = 120;
constexpr std::uintptr_t game_get_tick_count_import = 0x4dbb74c;

bool gesture_dispatch_active(std::optional<std::uint32_t> phase) {
    return phase == gesture_waiting || phase == gesture_running;
}

std::uintptr_t read_gesture_clock(const Process& process) {
    const auto address = process.read<std::uintptr_t>(process.base() + game_get_tick_count_import).value_or(0);
    const auto local_address = reinterpret_cast<std::uintptr_t>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetTickCount"));
    MEMORY_BASIC_INFORMATION local{}, remote{};
    if (!address || !local_address ||
        VirtualQuery(reinterpret_cast<const void*>(local_address), &local, sizeof(local)) != sizeof(local) ||
        VirtualQueryEx(process.writer(), reinterpret_cast<const void*>(address), &remote, sizeof(remote)) != sizeof(remote) ||
        remote.Type != MEM_IMAGE || remote.State != MEM_COMMIT ||
        (remote.Protect != PAGE_EXECUTE && remote.Protect != PAGE_EXECUTE_READ &&
         remote.Protect != PAGE_EXECUTE_READWRITE && remote.Protect != PAGE_EXECUTE_WRITECOPY) ||
        address - reinterpret_cast<std::uintptr_t>(remote.AllocationBase) !=
            local_address - reinterpret_cast<std::uintptr_t>(local.AllocationBase)) return 0;
    return address;
}

struct GestureDispatch {
    explicit GestureDispatch(DWORD pid) : invocation(pid, pending_inventory_operations()) {}

    ~GestureDispatch() {
        // A hook that could not be removed can still reach its control page.
        // Keep both allocations in the game until its process exits.
        if (patched) invocation.page = nullptr;
        else if (control) VirtualFreeEx(invocation.process, reinterpret_cast<void*>(control), 0, MEM_RELEASE);
    }

    std::uintptr_t code() const { return reinterpret_cast<std::uintptr_t>(invocation.page); }

    bool install(const Process& process, DWORD pid, const GestureRequest& request, std::span<const GestureReward> rewards) {
        using namespace code_patch;
        const auto writer = process.writer();
        const auto clock = rewards.empty() ? 0 : read_gesture_clock(process);
        if (!rewards.empty() && !clock) return false;
        if (!invocation.reserve() || !DuplicateHandle(GetCurrentProcess(), writer, GetCurrentProcess(),
                                                       &invocation.process, 0, FALSE, DUPLICATE_SAME_ACCESS)) return false;
        site = process.base() + inventory_flush;
        if (!has_bytes(writer, site, inventory_flush_entry) ||
            !has_bytes(writer, process.base() + inventory_flush_caller, inventory_flush_call)) return false;

        const auto start = reinterpret_cast<std::uintptr_t>(Ds3GestureBridgeStart);
        size = reinterpret_cast<std::uintptr_t>(Ds3GestureBridgeEnd) - start;
        const auto control_offset = reinterpret_cast<std::uintptr_t>(Ds3GestureBridgeControl) - start;
        std::array<std::uint8_t, 2048> stub{};
        if (size > stub.size() || control_offset > size || size - control_offset != 2 * sizeof(std::uintptr_t)) return false;
        control = reinterpret_cast<std::uintptr_t>(VirtualAllocEx(writer, nullptr, sizeof(GestureDispatchControl),
                                                                 MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        invocation.page = static_cast<std::uint8_t*>(
            VirtualAllocEx(writer, nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        if (!control || !invocation.page) return false;
        GestureDispatchControl state{};
        state.phase = gesture_canceled;
        state.request = request;
        state.count = static_cast<std::uint32_t>(rewards.size());
        state.notice_clock = clock;
        std::ranges::copy(rewards, state.rewards.begin());
        const std::array pointers{control, site + inventory_flush_entry.size()};
        std::memcpy(stub.data(), Ds3GestureBridgeStart, size);
        std::memcpy(stub.data() + control_offset, pointers.data(), sizeof(pointers));
        DWORD previous{};
        if (!remote_write(writer, control, &state, sizeof(state)) || !remote_write(writer, code(), stub.data(), size) ||
            !VirtualProtectEx(writer, invocation.page, size, PAGE_EXECUTE_READ, &previous) ||
            !FlushInstructionCache(writer, invocation.page, size)) return false;

        SuspendedThreads stopped;
        if (!stopped.capture(pid) || !stopped.outside(site, inventory_flush_entry.size()) ||
            !has_bytes(writer, site, inventory_flush_entry)) return false;
        patched = true;
        if (write_code(writer, site, absolute_jump<inventory_flush_entry.size()>(code()), protection) &&
            remote_write(writer, control, &gesture_waiting, sizeof(gesture_waiting))) return true;
        if (write_code(writer, site, inventory_flush_entry, protection)) patched = false;
        return false;
    }

    std::optional<std::uint32_t> phase() const {
        std::uint32_t value{};
        if (!code_patch::remote_read(invocation.process, control, &value, sizeof(value))) return std::nullopt;
        return value;
    }

    bool clear(DWORD pid) {
        using namespace code_patch;
        if (!patched) return true;
        const auto writer = invocation.process;
        if (WaitForSingleObject(writer, 0) == WAIT_OBJECT_0) {
            patched = false;
            return true;
        }
        if (phase() == gesture_running) return false;
        SuspendedThreads stopped;
        if (!stopped.capture(pid) || !stopped.outside(site, inventory_flush_entry.size(), code(), size)) return false;
        const auto state = phase();
        if (!state || *state == gesture_running) return false;
        if (*state == gesture_waiting &&
            !remote_write(writer, control, &gesture_canceled, sizeof(gesture_canceled))) return false;
        if (!has_bytes(writer, site, inventory_flush_entry) &&
            (!has_bytes(writer, site, absolute_jump<inventory_flush_entry.size()>(code())) ||
             !write_code(writer, site, inventory_flush_entry, protection))) return false;
        patched = false;
        return true;
    }

    Invocation invocation;
    std::uintptr_t site{}, control{};
    std::size_t size{};
    DWORD protection{};
    bool patched{};
    ULONGLONG run_until{};
};

std::mutex deferred_gesture_mutex;
std::map<DWORD, std::unique_ptr<GestureDispatch>> deferred_gestures;

void defer_gesture(DWORD pid, std::unique_ptr<GestureDispatch> dispatch) {
    std::scoped_lock lock(deferred_gesture_mutex);
    deferred_gestures.emplace(pid, std::move(dispatch));
}

void finish_deferred_gesture() {
    std::scoped_lock lock(deferred_gesture_mutex);
    std::erase_if(deferred_gestures, [](const auto& entry) {
        auto& dispatch = *entry.second;
        if (dispatch.run_until > GetTickCount64() && gesture_dispatch_active(dispatch.phase()))
            return false;
        return dispatch.clear(entry.first);
    });
}

bool gesture_dispatch_exists(DWORD pid) {
    std::scoped_lock lock(deferred_gesture_mutex);
    return deferred_gestures.contains(pid);
}

struct SaleParameters {
    std::uintptr_t world_slot, game_data_slot, game_manager_slot, player, attributes;
    std::uintptr_t slot, price, allowed, slot_status, adjust, wallet;
    int wallet_limit;
    std::uint32_t quantity;
    std::int64_t total_price;
};

static_assert(offsetof(SaleParameters, slot) == 0x28 && offsetof(SaleParameters, price) == 0x30);
static_assert(offsetof(SaleParameters, allowed) == 0x38 && offsetof(SaleParameters, slot_status) == 0x40);
static_assert(offsetof(SaleParameters, adjust) == 0x48 && offsetof(SaleParameters, wallet) == 0x50);
static_assert(offsetof(SaleParameters, wallet_limit) == 0x58 && offsetof(SaleParameters, quantity) == 0x5c);
static_assert(offsetof(SaleParameters, total_price) == 0x60 && sizeof(SaleParameters) == 0x68);
static_assert(sizeof(SaleSlot) == 8 && offsetof(SaleSlot, handle) == 4);
static_assert(sizeof(SaleCopy) == 0x20 && offsetof(SaleCopy, retained) == 8 &&
              offsetof(SaleCopy, item_id) == 0x10 && offsetof(SaleCopy, unit_price) == 0x14 &&
              offsetof(SaleCopy, before) == 0x18 && offsetof(SaleCopy, quantity) == 0x1c);

Result win_error(const wchar_t* zh, const wchar_t* en) {
    const auto error = std::to_wstring(GetLastError());
    return {false, LocalizedText{std::wstring(zh) + L"（Windows " + error + L"）。",
                                 std::wstring(en) + L" (Windows error " + error + L")."}};
}

}

std::optional<InventoryCount> read_inventory_count(const Process& process, std::uintptr_t attributes,
                                                   std::uint32_t item_id) {
    if (!process.alive() || !readable_address(attributes) || !valid_item_id(item_id)) return std::nullopt;
    const auto manager_slot = process.base() + profile::game_data;
    const auto manager = process.ptr(manager_slot);
    if (!manager || process.ptr(manager + 0x10) != attributes) return std::nullopt;

    const auto carried = attributes + carried_inventory_offset;
    const auto storage = process.ptr(attributes + storage_inventory_offset);
    const auto carried_layout = inventory_layout(process, carried);
    const auto storage_layout = inventory_layout(process, storage);
    if (!carried_layout || !storage_layout) return std::nullopt;

    const auto carried_count = count_inventory_item(process, *carried_layout, item_id);
    const auto stored_count = count_inventory_item(process, *storage_layout, item_id);
    if (!carried_count || !stored_count ||
        count_inventory_item(process, *carried_layout, item_id) != carried_count ||
        count_inventory_item(process, *storage_layout, item_id) != stored_count ||
        inventory_layout(process, carried) != carried_layout ||
        inventory_layout(process, storage) != storage_layout ||
        process.ptr(attributes + storage_inventory_offset) != storage ||
        process.ptr(manager + 0x10) != attributes || process.ptr(manager_slot) != manager)
        return std::nullopt;

    return InventoryCount{attributes, carried, storage, *carried_count, *stored_count, manager, item_id};
}

std::optional<std::vector<std::uint32_t>> read_collection_inventory(const Process& process,
                                                                    std::uintptr_t attributes) {
    const auto manager_slot = process.base() + profile::game_data;
    const auto manager = process.ptr(manager_slot);
    if (!manager || process.ptr(manager + 0x10) != attributes) return std::nullopt;

    const auto carried = attributes + carried_inventory_offset;
    const auto storage = process.ptr(attributes + storage_inventory_offset);
    const auto carried_layout = inventory_layout(process, carried);
    const auto storage_layout = inventory_layout(process, storage);
    if (!carried_layout || !storage_layout) return std::nullopt;

    std::vector<InventoryEntry> entries;
    std::vector<std::uint32_t> items, recheck;
    const auto collect = [&](std::vector<std::uint32_t>& ids) {
        for (const auto& layout : {*carried_layout, *storage_layout}) {
            const std::array banks{std::pair{layout.first_bank, layout.first_count},
                                   std::pair{layout.second_bank, layout.second_count}};
            for (const auto& [bank, count] : banks) {
                if (!count) continue;
                entries.resize(count);
                if (!process.read_bytes(bank, entries.data(), count * sizeof(InventoryEntry))) return false;
                for (const auto& entry : entries) {
                    // Rings and spell goods use distinct IDs. Other inventory kinds are irrelevant.
                    const auto kind = entry.item_id >> 28;
                    if (!entry.handle || (kind != 2 && kind != 4) || !valid_item_id(entry.item_id)) continue;
                    if (kind == 4 && (!entry.quantity || entry.quantity > inventory_quantity_limit)) continue;
                    ids.push_back(entry.item_id);
                }
            }
        }
        std::ranges::sort(ids);
        ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
        return true;
    };
    if (!collect(items) || !collect(recheck) || items != recheck ||
        inventory_layout(process, carried) != carried_layout || inventory_layout(process, storage) != storage_layout ||
        process.ptr(attributes + storage_inventory_offset) != storage || process.ptr(manager + 0x10) != attributes ||
        process.ptr(manager_slot) != manager)
        return std::nullopt;
    return items;
}

std::optional<CarriedInventory> read_carried_inventory(const Process& process, std::uintptr_t attributes) {
    const auto manager_slot = process.base() + profile::game_data;
    const auto manager = process.ptr(manager_slot);
    if (!manager || !attributes || process.ptr(manager + 0x10) != attributes) return std::nullopt;
    const auto carried = attributes + carried_inventory_offset;
    const auto layout = inventory_layout(process, carried);
    if (!layout) return std::nullopt;
    const auto read_entries = [&](std::vector<InventoryEntry>& entries) {
        entries.resize(layout->first_count + layout->second_count);
        return (!layout->first_count || process.read_bytes(layout->first_bank, entries.data(),
                                                          layout->first_count * sizeof(InventoryEntry))) &&
               (!layout->second_count || process.read_bytes(layout->second_bank, entries.data() + layout->first_count,
                                                             layout->second_count * sizeof(InventoryEntry)));
    };

    CarriedInventory inventory;
    std::vector<InventoryEntry> again;
    const auto equipped = process.read<EquippedSlots>(attributes + equipped_slots_offset);
    const auto souls = process.read<int>(attributes + 0x74);
    if (!equipped || !souls || *souls < 0 || *souls > inventory_soul_limit ||
        !read_entries(inventory.entries) || !read_entries(again) || inventory.entries != again ||
        process.read<EquippedSlots>(attributes + equipped_slots_offset) != equipped ||
        inventory_layout(process, carried) != layout || process.ptr(manager + 0x10) != attributes ||
        process.ptr(manager_slot) != manager)
        return std::nullopt;
    inventory.equipped = *equipped;
    inventory.souls = *souls;
    return inventory;
}

bool same_inventory_context(const InventoryCount& before, const InventoryCount& after) {
    return before.manager && before.manager == after.manager && before.attributes == after.attributes &&
           before.carried_context == after.carried_context && before.storage_context == after.storage_context &&
           before.item_id == after.item_id;
}

std::optional<InventoryDelta> verify_inventory_delta(const InventoryCount& before, const InventoryCount& after,
                                                      int requested) {
    if (requested <= 0 || !same_inventory_context(before, after) ||
        before.carried < 0 || before.stored < 0 ||
        after.carried < before.carried || after.stored < before.stored) return std::nullopt;
    const auto carried = after.carried - before.carried;
    const auto stored = after.stored - before.stored;
    if (carried > requested || stored > requested - carried || !(carried || stored)) return std::nullopt;
    return InventoryDelta{carried, stored};
}

bool inventory_operation_in_flight(unsigned long pid) {
    finish_deferred_gesture();
    const auto& registry = pending_inventory_operations();
    std::scoped_lock lock(registry->mutex);
    return registry->processes.contains(pid);
}

bool maintain_gesture_dispatch(unsigned long pid, bool cancel) {
    if (cancel) {
        std::scoped_lock lock(deferred_gesture_mutex);
        if (const auto current = deferred_gestures.find(pid); current != deferred_gestures.end())
            current->second->run_until = 0;
    }
    finish_deferred_gesture();
    return !cancel || !gesture_dispatch_exists(pid);
}

Result grant_inventory(HANDLE process, std::uintptr_t map_item_global,
                       std::uintptr_t inventory_function, std::uintptr_t addable_quantity_function,
                       GrantActor actor, std::uint32_t id, int quantity, bool& may_have_changed) {
    const item_timing::Scope timing("grant.native.call");
    may_have_changed = false;
    if (!valid_item_id(id))
        return {false, LocalizedText{L"物品编号无效。", L"Invalid item ID."}};
    const bool stackable_type = item_accepts_quantity(id);
    if (quantity < 1 || quantity > (stackable_type ? 999 : 1))
        return {false, stackable_type
            ? LocalizedText{L"数量须在 1 到 999 之间。", L"Enter a quantity from 1 to 999."}
            : LocalizedText{L"此类物品每次只能获取 1 个。", L"Only one item of this type can be added per request."}};
    if (!readable_address(actor.image) || !readable_address(actor.player) || !readable_address(actor.attributes) ||
        map_item_global != actor.image + profile::map_item ||
        inventory_function != actor.image + profile::give_item ||
        addable_quantity_function != actor.image + profile::addable_quantity)
        return {false, LocalizedText{L"无法核对本次获取请求的角色或游戏入口。", L"Could not verify the character or the game's item grant function."}};

    std::uintptr_t manager{};
    if (!read(process, map_item_global, manager) || !readable_address(manager))
        return {false, LocalizedText{L"游戏背包尚未就绪。", L"The game inventory is not ready yet."}};
    const GrantParameters parameters{
        map_item_global, manager, inventory_function, stackable_type ? addable_quantity_function : 0,
        {1, id, quantity, -1},
        actor.image + profile::world_char, actor.player,
        actor.image + profile::game_data, actor.attributes, actor.image + profile::game_manager,
    };
    if (!actor_matches(process, parameters))
        return {false, LocalizedText{
            L"当前角色、背包或离线状态已变化，请重新确认。",
            L"Your character, inventory, or offline status changed. Check in-game before trying again."}};
    std::array<std::uint8_t, 16> prologue{};
    if (!read(process, inventory_function, prologue) || prologue != inventory_prologue)
        return {false, LocalizedText{L"当前游戏的物品获取入口未通过校验。", L"The game's item grant function failed validation."}};
    if (stackable_type && (!read(process, addable_quantity_function, prologue)
                          || prologue != addable_quantity_prologue))
        return {false, LocalizedText{L"当前游戏的物品容量查询入口未通过校验。", L"The game's item capacity check failed validation."}};
    const DWORD pid = GetProcessId(process);
    if (!pid) return win_error(L"无法识别当前游戏进程", L"Could not identify the game process");

    auto invocation = std::make_unique<Invocation>(pid, pending_inventory_operations());
    if (!invocation->reserve())
        return {false, LocalizedText{
            L"上一条获取请求仍在执行，请先核对游戏背包。",
            L"The previous request is still running. Check your in-game inventory."}};
    const HANDLE self = GetCurrentProcess();
    if (!DuplicateHandle(self, process, self, &invocation->process, 0, FALSE, DUPLICATE_SAME_ACCESS))
        return win_error(L"无法保留本次请求所需的游戏句柄", L"Could not retain access to the game process for this request");
    invocation->cleanup = CreateThreadpoolWait(Invocation::on_completion, invocation.get(), nullptr);
    if (!invocation->cleanup)
        return win_error(L"无法准备物品获取请求的清理工作", L"Could not prepare cleanup for the item request");

    const std::size_t page_size = parameters_offset + sizeof(parameters);
    invocation->page = static_cast<std::uint8_t*>(
        VirtualAllocEx(process, nullptr, page_size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!invocation->page) return win_error(L"无法准备本次物品获取请求", L"Could not prepare the item request");
    if (!write(process, invocation->page, grant_worker.data(), grant_worker.size())
        || !write(process, invocation->page + parameters_offset, &parameters, sizeof(parameters)))
        return win_error(L"无法写入本次物品获取请求", L"Could not write the item request");
    DWORD previous_protection{};
    if (!VirtualProtectEx(process, invocation->page, page_size, PAGE_EXECUTE_READ, &previous_protection)
        || !FlushInstructionCache(process, invocation->page, grant_worker.size()))
        return win_error(L"无法准备本次物品获取请求的执行入口", L"Could not prepare the game entry point for this item request");

    if (!actor_matches(process, parameters))
        return {false, LocalizedText{
            L"当前角色、背包或离线状态已变化，请重新确认。",
            L"Your character, inventory, or offline status changed. Check in-game before trying again."}};
    invocation->thread = CreateRemoteThread(process, nullptr, 0,
        reinterpret_cast<LPTHREAD_START_ROUTINE>(invocation->page), invocation->page + parameters_offset, 0, nullptr);
    if (!invocation->thread) return win_error(L"游戏未能启动物品获取请求", L"The game could not start the item request");
    may_have_changed = true;
    const auto wait = [&] {
        const item_timing::Scope timing("grant.native.wait");
        return WaitForSingleObject(invocation->thread, grant_wait_ms);
    }();
    if (wait != WAIT_OBJECT_0) {
        // The worker can still be using the page. Retain it and serialize grants
        // to this process until the wait callback observes worker completion.
        auto* deferred = invocation.release();
        SetThreadpoolWait(deferred->cleanup, deferred->thread, nullptr);
        return {false, LocalizedText{
            L"已发出物品获取请求，暂时无法确认结果。请先核对游戏背包。",
            L"The request was sent and has not been confirmed yet. Check your in-game inventory."}};
    }

    DWORD submitted{};
    if (!GetExitCodeThread(invocation->thread, &submitted))
        return {false, LocalizedText{L"物品获取请求已结束，请在游戏中核对结果。", L"The item request ended. Check the result in-game."}};
    if (submitted == context_changed || submitted == 0) {
        may_have_changed = false;
        return {false, submitted == context_changed
            ? LocalizedText{L"当前角色、背包或离线状态已变化，请重新确认。",
                            L"Your character, inventory, or offline status changed. Check in-game before trying again."}
            : LocalizedText{L"此物品已达到游戏容量上限。", L"You have reached the capacity limit for this item."}};
    }
    if (submitted > static_cast<DWORD>(quantity))
        return {false, LocalizedText{L"游戏未确认此次物品获取，请先核对背包。", L"The game did not confirm this grant. Check your inventory."}};
    const auto count = std::to_wstring(submitted);
    return {true, LocalizedText{L"已提交 " + count + L" 个物品，请在背包或库存箱核对。",
                                L"Requested ×" + count + L". Check your inventory or storage box."},
            static_cast<double>(submitted)};
}

bool verify_inventory_sale(const Process& process) {
    if (!process.alive() || !process.base()) return false;
    for (const auto& anchor : {sale_slot, sale_price, sale_allowed, sale_slot_status, sale_adjust, sale_wallet}) {
        if (process.read<decltype(SaleEntryPoint::bytes)>(process.base() + anchor.offset) != anchor.bytes)
            return false;
    }
    return true;
}

SaleExecution execute_inventory_sale(const Process& process, const InventoryOwner& owner, std::span<const SaleCopy> plan,
                                     std::int64_t total_price) {
    const HANDLE writer = process.writer();
    if (!writer || GetProcessId(writer) != owner.pid || !verify_inventory_sale(process) ||
        plan.empty() || plan.size() > inventory_entry_limit || total_price <= 0 || total_price > inventory_soul_limit)
        return {};

    std::int64_t remaining = total_price;
    std::uint64_t requested_units{};
    for (const auto& slot : plan) {
        if (!slot.quantity || slot.quantity > slot.before || slot.before > inventory_quantity_limit ||
            slot.unit_price <= 0) return {};
        remaining -= static_cast<std::int64_t>(slot.unit_price) * slot.quantity;
        if (remaining < 0) return {};
        requested_units += slot.quantity;
    }
    if (remaining) return {};

    const auto base = process.base();
    const SaleParameters data{
        base + profile::world_char, base + profile::game_data, base + profile::game_manager,
        owner.player, owner.attributes, base + sale_slot.offset, base + sale_price.offset,
        base + sale_allowed.offset, base + sale_slot_status.offset, base + sale_adjust.offset,
        base + sale_wallet.offset, inventory_soul_limit, static_cast<std::uint32_t>(plan.size()), total_price,
    };
    const auto size = reinterpret_cast<std::uintptr_t>(Ds3InventorySaleEnd) -
                      reinterpret_cast<std::uintptr_t>(Ds3InventorySaleStart);
    if (!size || size > 4096) return {};
    const auto data_offset = (size + 15) & ~std::size_t{15};
    const auto list_size = plan.size_bytes();
    const auto page_size = data_offset + sizeof(data) + list_size;
    auto invocation = std::make_unique<Invocation>(owner.pid, pending_inventory_operations());
    if (!invocation->reserve()) return {};
    const HANDLE self = GetCurrentProcess();
    if (!DuplicateHandle(self, writer, self, &invocation->process, 0, FALSE, DUPLICATE_SAME_ACCESS)) return {};
    invocation->cleanup = CreateThreadpoolWait(Invocation::on_completion, invocation.get(), nullptr);
    if (!invocation->cleanup) return {};
    invocation->page = static_cast<std::uint8_t*>(
        VirtualAllocEx(writer, nullptr, page_size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!invocation->page) return {};
    auto* parameters = invocation->page + data_offset;
    DWORD previous{};
    if (!write(writer, invocation->page, Ds3InventorySaleStart, size) ||
        !write(writer, parameters, &data, sizeof(data)) ||
        !write(writer, parameters + sizeof(data), plan.data(), list_size) ||
        !VirtualProtectEx(writer, invocation->page, page_size, PAGE_EXECUTE_READ, &previous) ||
        !FlushInstructionCache(writer, invocation->page, size))
        return {};

    invocation->thread = CreateRemoteThread(writer, nullptr, 0,
        reinterpret_cast<LPTHREAD_START_ROUTINE>(invocation->page), parameters, 0, nullptr);
    if (!invocation->thread) return {};
    if (WaitForSingleObject(invocation->thread, grant_wait_ms) != WAIT_OBJECT_0) {
        auto* deferred = invocation.release();
        SetThreadpoolWait(deferred->cleanup, deferred->thread, nullptr);
        return {true, std::nullopt};
    }
    DWORD sold{};
    if (!GetExitCodeThread(invocation->thread, &sold) || sold > requested_units)
        return {true, std::nullopt};
    return {true, static_cast<unsigned>(sold)};
}

namespace {

bool gesture_actor_matches(const Process& process, const InventoryOwner& owner) {
    const auto base = process.base();
    const auto player = process.ptr(process.ptr(base + profile::world_char) + 0x80);
    const auto game_data = process.ptr(base + profile::game_data);
    const auto settings = process.ptr(game_data + 0x58);
    const auto game_manager = process.ptr(base + profile::game_manager);
    const auto stats = process.ptr(process.ptr(player + 0x1f90) + 0x18);
    return Process::checked_pointer(owner.player) && player == owner.player &&
           process.ptr(game_data + 0x10) == owner.attributes &&
           process.read<std::uint8_t>(settings + 0x20) == 1 &&
           process.read<std::uint8_t>(game_manager + 0xb1c) == 0 &&
           process.read<std::uint32_t>(base + profile::loading_flags) == 0 &&
           process.read<int>(stats + 0xd8).value_or(0) > 0;
}

struct GestureExecution {
    GestureUnlockResult result;
    std::array<std::uint8_t, gesture_count> outcomes{};
};

GestureExecution execute_gesture_reward(const Process& process, DWORD pid, const GestureRequest& request,
                                        std::span<const GestureReward> rewards) {
    auto dispatch = std::make_unique<GestureDispatch>(pid);
    if (!dispatch->install(process, pid, request, rewards)) {
        if (!dispatch->clear(pid)) defer_gesture(pid, std::move(dispatch));
        return {GestureUnlockResult::failed};
    }

    const auto start = GetTickCount64();
    const auto wait_ms = rewards.empty() ? grant_wait_ms : rewards.size() == 1 ? single_gesture_wait_ms : 0;
    auto phase = dispatch->phase();
    while (gesture_dispatch_active(phase) && GetTickCount64() - start < wait_ms) {
        Sleep(8);
        phase = dispatch->phase();
    }
    if (!rewards.empty() && gesture_dispatch_active(phase)) {
        // The game owns the cadence. Keep the operation live between frames
        // while the trainer continues to poll and update its own window.
        dispatch->run_until = start + gesture_dispatch_timeout_ms;
        defer_gesture(pid, std::move(dispatch));
        return {GestureUnlockResult::pending};
    }
    const bool removed = dispatch->clear(pid);
    const auto final_phase = dispatch->phase();
    const auto code = process.read<std::uint32_t>(dispatch->control + offsetof(GestureDispatchControl, result));
    const bool outcomes_ready = final_phase == gesture_done || (!rewards.empty() && final_phase == gesture_canceled && code == 1);
    GestureExecution execution{GestureUnlockResult::pending};
    if (outcomes_ready && code == 1 && !rewards.empty()) {
        const auto address = dispatch->control + offsetof(GestureDispatchControl, outcomes);
        if (process.read_bytes(address, execution.outcomes.data(), rewards.size()))
            execution.result = GestureUnlockResult::unlocked;
    } else if (outcomes_ready && (code == 1 || code == 2)) {
        execution.result = code == 1 ? GestureUnlockResult::unlocked : GestureUnlockResult::already_unlocked;
    } else if ((removed && final_phase == gesture_canceled) || (final_phase == gesture_done && code == 0)) {
        execution.result = GestureUnlockResult::failed;
    }
    if (!removed) {
        defer_gesture(pid, std::move(dispatch));
    }
    return execution;
}

} // namespace

GestureBatchResult unlock_gestures(const Process& process, const InventoryOwner& owner, std::span<const std::uint32_t> ids) {
    const auto writer = process.writer();
    if (!writer || !owner.pid || GetProcessId(writer) != owner.pid || ids.empty() || ids.size() > gesture_count ||
        !gesture_actor_matches(process, owner)) return {GestureUnlockResult::invalid};
    if (inventory_operation_in_flight(owner.pid) || gesture_dispatch_exists(owner.pid))
        return {GestureUnlockResult::busy};

    const auto before = read_gesture_records(process, owner.attributes);
    if (!before) return {GestureUnlockResult::invalid};
    GestureBatchResult result{GestureUnlockResult::unlocked};
    std::bitset<gesture_count> selected;
    std::array<GestureReward, gesture_count> rewards{};
    std::size_t count{};
    for (const auto id : ids) {
        if (!id || id > gesture_count) return {GestureUnlockResult::invalid};
        if (selected.test(id - 1)) continue;
        selected.set(id - 1);
        const auto unlocked = before->unlocked(id);
        if (!unlocked) return {GestureUnlockResult::invalid};
        if (*unlocked) {
            ++result.already;
            continue;
        }
        const auto reward = read_gesture_reward(process, id);
        if (!reward) return {GestureUnlockResult::invalid};
        rewards[count++] = *reward;
    }
    if (!count) {
        result.result = GestureUnlockResult::already_unlocked;
        return result;
    }
    const auto request = make_gesture_request(process, owner, *before, rewards.front().id);
    if (!request) return {GestureUnlockResult::invalid};
    const auto execution = execute_gesture_reward(process, owner.pid, *request, std::span(rewards).first(count));
    result.result = execution.result;
    if (execution.result != GestureUnlockResult::unlocked) return result;
    const auto after = read_gesture_records(process, owner.attributes);
    if (!after || after->data != before->data || !gesture_actor_matches(process, owner))
        return {GestureUnlockResult::pending, 0, result.already};
    for (std::size_t i = 0; i < count; ++i) {
        if (after->unlocked(rewards[i].id) != true) continue;
        const auto outcome = execution.outcomes[i];
        if (outcome == 2) ++result.already;
        else if (outcome == 1 || outcome == 5) {
            ++result.unlocked;
            if (outcome == 5) ++result.flags_pending;
        }
    }
    return result;
}

GestureUnlockResult unlock_gesture(const Process& process, const InventoryOwner& owner, std::uint32_t id) {
    const auto result = unlock_gestures(process, owner, std::span(&id, 1));
    if (result.result != GestureUnlockResult::unlocked) return result.result;
    if (result.flags_pending) return GestureUnlockResult::flag_pending;
    if (result.unlocked) return GestureUnlockResult::unlocked;
    return result.already ? GestureUnlockResult::already_unlocked : GestureUnlockResult::failed;
}

GestureUnlockResult sync_completed_gesture_flags(const Process& process, const InventoryOwner& owner) {
    const auto writer = process.writer();
    if (!writer || !owner.pid || GetProcessId(writer) != owner.pid || !gesture_actor_matches(process, owner))
        return GestureUnlockResult::invalid;
    if (inventory_operation_in_flight(owner.pid) || gesture_dispatch_exists(owner.pid))
        return GestureUnlockResult::busy;
    const auto before = read_gesture_records(process, owner.attributes);
    const auto request = before ? make_gesture_request(process, owner, *before, 0) : std::nullopt;
    if (!request) return GestureUnlockResult::invalid;
    const auto execution = execute_gesture_reward(process, owner.pid, *request, {});
    if (execution.result != GestureUnlockResult::unlocked && execution.result != GestureUnlockResult::already_unlocked)
        return execution.result;
    if (!gesture_actor_matches(process, owner) || read_gesture_flag_sync(process, owner) != true)
        return GestureUnlockResult::pending;
    return execution.result;
}

} // namespace ds3
