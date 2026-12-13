#pragma once

#include "app.hpp"

#include <algorithm>
#include <bitset>
#include <cstdint>
#include <vector>

namespace ds3 {

enum class OwnerKind { image, player, stats, attributes, drop_table, terrain_table };
enum class Ownership { current, detached, unknown };

struct WriteOwner {
    OwnerKind kind{};
    std::uintptr_t object{};
    std::uintptr_t player{};
    std::uintptr_t attributes{};

    bool operator==(const WriteOwner&) const = default;
};

struct WriteField {
    std::uintptr_t address{};
    WriteOwner owner{};
    std::uint64_t mask{};
    unsigned size{};
    bool protect{};

    bool operator==(const WriteField&) const = default;
};

class OverrideJournal {
public:
    template<class Memory>
    bool acquire(const Memory& memory, Action action, WriteField field, std::uint64_t value,
                 std::optional<std::uint64_t> expected = {}) {
        std::uint64_t actual{};
        if (!memory.read_bytes(field.address, &actual, field.size)) return false;
        value &= field.mask;
        const auto before = actual & field.mask;
        if (expected && before != *expected) return false;
        const std::size_t claim = static_cast<std::size_t>(action);
        // Disjoint ranges stay sorted. Masks sharing a range are adjacent, so
        // adding a large, increasing sequence of weights avoids a full scan.
        const auto end_address = [](const Record& record) {
            return record.field.address + record.field.size;
        };
        auto position = records_.end();
        if (!records_.empty() && field.address < end_address(records_.back()))
            position = std::ranges::upper_bound(records_, field.address, {}, end_address);
        for (; position != records_.end(); ++position) {
            auto& record = *position;
            const auto& other = record.field;
            if (other.address >= field.address + field.size) break;
            if (other.address != field.address || other.size != field.size || other.owner != field.owner) return false;
            if (!(other.mask & field.mask)) continue;
            if (other != field || record.after != value || before != value) return false;
            record.claims.set(claim);
            claims_.set(claim);
            return true;
        }

        Record& record = *records_.emplace(position, field, before, value, Claims{});
        record.claims.set(claim);
        claims_.set(claim);
        if (before == value) return true;
        const auto updated = (actual & ~field.mask) | value;
        // A failed write can have transferred bytes. Reserve its restore record first.
        return memory.write_bytes(field.address, &updated, field.size, field.protect) &&
               matches(memory, record, value);
    }

    template<class Memory, class ResolveOwner>
    bool release(const Memory& memory, Action action, ResolveOwner&& resolve_owner) {
        const auto claim = static_cast<std::size_t>(action);
        if (!contains(action)) return true;
        std::erase_if(records_, [&](Record& record) {
            if (!record.claims.test(claim)) return false;
            if (record.claims.count() > 1) {
                record.claims.reset(claim);
                return false;
            }
            if (record.before == record.after) return true;
            const auto& field = record.field;
            const auto ownership = resolve_owner(field.owner);
            if (ownership == Ownership::detached) return true;
            if (ownership == Ownership::unknown) return false;

            std::uint64_t actual{};
            if (!memory.read_bytes(field.address, &actual, field.size)) return false;
            const auto masked = actual & field.mask;
            if (masked == record.before) return true;
            if (masked != record.after) return false;
            const auto restored = (actual & ~field.mask) | record.before;
            return memory.write_bytes(field.address, &restored, field.size, field.protect) &&
                   matches(memory, record, record.before);
        });
        claims_.set(claim, std::ranges::any_of(records_, [claim](const Record& record) {
            return record.claims.test(claim);
        }));
        return !contains(action);
    }

    void commit(Action action) {
        if (!contains(action)) return;
        const auto claim = static_cast<std::size_t>(action);
        std::erase_if(records_, [claim](Record& record) {
            record.claims.reset(claim);
            return record.claims.none();
        });
        claims_.reset(claim);
    }

    bool contains(Action action) const {
        const auto claim = static_cast<std::size_t>(action);
        return claim < claims_.size() && claims_.test(claim);
    }

    bool empty() const { return records_.empty(); }
    void clear() {
        records_.clear();
        claims_.reset();
    }

private:
    using Claims = std::bitset<static_cast<std::size_t>(Action::count)>;

    struct Record {
        WriteField field;
        std::uint64_t before, after;
        Claims claims;
    };

    template<class Memory>
    static bool matches(const Memory& memory, const Record& record, std::uint64_t expected) {
        std::uint64_t value{};
        return memory.read_bytes(record.field.address, &value, record.field.size) &&
               (value & record.field.mask) == expected;
    }

    std::vector<Record> records_;
    Claims claims_;
};

}
