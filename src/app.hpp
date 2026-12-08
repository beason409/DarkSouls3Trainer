#pragma once

#include "collection_progress.hpp"
#include "localization.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include <windows.h>

namespace ds3 {

enum class Action {
    health, focus, stamina, items_unlimited, weight, durability, drop_rate,
    souls_unlimited, souls_add, one_hit, position_save, position_warp,
    position_undo, speed, souls_keep, status_immunity, terrain_immunity, enemy_freeze,
    vigor, attunement, endurance, vitality, strength, dexterity, intelligence,
    faith, luck, reset_level, edit_attributes, god_mode, count
};

constexpr bool is_attribute(Action action) { return action >= Action::vigor && action <= Action::luck; }
constexpr std::size_t attribute_index(Action action) {
    return static_cast<std::size_t>(action) - static_cast<std::size_t>(Action::vigor);
}
constexpr std::size_t attribute_count = attribute_index(Action::luck) + 1;
constexpr int attribute_max = 99;

struct AttributeSnapshot {
    std::uint64_t character_generation{};
    std::array<int, attribute_count> values{};
    int level{};

    bool operator==(const AttributeSnapshot&) const = default;
};

struct AttributeChanges {
    AttributeSnapshot baseline;
    std::array<std::optional<int>, attribute_count> targets;
};

struct Result {
    bool ok{};
    LocalizedText message;
    std::optional<double> amount;

    Result() = default;
    Result(bool ok, LocalizedText message, std::optional<double> amount = {})
        : ok(ok), message(std::move(message)), amount(amount) {}
};

struct Status {
    bool found{};
    bool writable{};
    unsigned long pid{};
    LocalizedText message;
    bool armed{};
};

struct Item {
    std::uint32_t id{};
    std::wstring category;
    std::wstring name_en;
    std::wstring name_zh;
};

constexpr bool item_accepts_quantity(std::uint32_t id) {
    return id < 0x0007'0000u || (id >= 0x4000'0001u && id <= 0x400f'ffffu);
}

class App {
public:
    explicit App(HINSTANCE instance);
    ~App();

    void poll();
    const Status& status() const;
    const std::vector<Item>& items() const;
    bool requested(Action action) const;
    bool enabled(Action action) const;
    bool available(Action action) const;
    Result unlock();
    Result invoke(Action action, double value = 0);
    std::optional<AttributeSnapshot> read_attributes() const;
    std::optional<CollectionProgress> read_collections() const;
    Result edit_attributes(const AttributeChanges& changes);
    Result grant(const Item& item, int quantity);
    std::optional<Result> take_grant_receipt();
    bool grant_pending() const;
    bool can_grant() const;
    Result prepare_close();
    int run_probe() const;

private:
    struct State;
    std::unique_ptr<State> state_;
};

}
