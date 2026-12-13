#pragma once

// Stats as the game holds them (docs/game/data.md "Stats"): a stat's id by
// its name (Stats.dat's Id), and a stat's value in a container chain.

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace poe2::game {

// Stat ids by name: row index + 1 of Stats.dat (data.md "Stat ids"), read
// once from the table a StatContainer keeps.
class StatIds {
   public:
    // From the chain at `container` (its StatContainer's Stats.dat); false
    // (with `why`) when the table does not read as Stats.dat.
    bool load(std::uintptr_t container, std::string* why);
    [[nodiscard]] bool loaded() const { return !ids_.empty(); }
    // 0 when no stat has this name.
    [[nodiscard]] std::int32_t id(std::string_view name) const;
    // The id of the stat whose Stats.dat row is at `row` (as a data row's
    // Stats list holds it); 0 when it is not a row of the table.
    [[nodiscard]] std::int32_t id_of_row(std::uintptr_t row) const;
    // "#id" when no stat has this id.
    [[nodiscard]] std::string name(std::int32_t id) const;

   private:
    std::unordered_map<std::string, std::int32_t> ids_;
    std::vector<std::string> names_;  // by id - 1
    std::uintptr_t rows_ = 0;
};

// A stat's value as the game's get reads it: the container's own (a
// StatOverlay's pairs, a StatContainer's entries), else its parent's; 0 when
// none holds it.
std::int32_t stat_value(std::uintptr_t container, std::int32_t id);

}  // namespace poe2::game
