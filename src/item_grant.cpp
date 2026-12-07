#include "item_grant.hpp"
#include "item_timing.hpp"
#include "process.hpp"
#include "profile.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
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
constexpr std::uintptr_t carried_inventory_offset = 0x3d0;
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

struct InventoryEntry {
    std::uint32_t handle;
    std::uint32_t item_id;
    std::uint32_t quantity;
    std::uint32_t display_order;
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

struct PendingGrants {
    std::mutex mutex;
    std::set<DWORD> processes;
};

const std::shared_ptr<PendingGrants>& pending_grants() {
    static const auto registry = std::make_shared<PendingGrants>();
    return registry;
}

struct Invocation {
    Invocation(DWORD process_id, std::shared_ptr<PendingGrants> registry)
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
    std::shared_ptr<PendingGrants> pending;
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

bool grant_in_flight(unsigned long pid) {
    const auto& registry = pending_grants();
    std::scoped_lock lock(registry->mutex);
    return registry->processes.contains(pid);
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

    auto invocation = std::make_unique<Invocation>(pid, pending_grants());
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

}
