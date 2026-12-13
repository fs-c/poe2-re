#include "game/stats.hpp"

#include "game/access.hpp"
#include "game/memory.hpp"
#include "game/offsets.hpp"

#include <optional>

namespace poe2::game {
namespace {

using std::uintptr_t;
namespace o = off;

// The chain's StatContainer (its root holds Stats.dat).
uintptr_t container_of(uintptr_t c) {
    for (int depth = 0; c != 0 && depth < 8; ++depth) {
        const std::uint32_t vt = vt_rva(c);
        if (vt == o::kVtStatContainer) {
            return c;
        }
        c = vt == o::kVtStatOverlay ? read_ptr(c + o::kStatOverlayParent) : 0;
    }
    return 0;
}

// Binary search of sorted {i32 id, ...} records of `size` bytes.
std::optional<std::int32_t> find(uintptr_t b, uintptr_t e, std::uint32_t size,
                                 std::uint32_t value, std::int32_t id) {
    if (b == 0 || e < b || (e - b) % size != 0 || (e - b) / size > 100000) {
        return std::nullopt;
    }
    std::uint64_t lo = 0, hi = (e - b) / size;
    while (lo < hi) {
        const std::uint64_t mid = (lo + hi) / 2;
        const auto at = read<std::int32_t>(b + mid * size);
        if (!at) {
            return std::nullopt;
        }
        if (*at < id) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    if (lo < (e - b) / size && read<std::int32_t>(b + lo * size).value_or(0) == id) {
        return read<std::int32_t>(b + lo * size + value);
    }
    return std::nullopt;
}

}  // namespace

bool StatIds::load(uintptr_t container, std::string* why) {
    const uintptr_t root = container_of(container);
    const uintptr_t table = read_ptr(read_ptr(root + o::kStatStatsDat) + o::kResourceData);
    const uintptr_t b = read_ptr(table);
    const uintptr_t e = read_ptr(table + 8);
    if (root == 0 || b == 0 || e <= b || (e - b) % o::kStatsRowSize != 0 ||
        read_wcstr(read_ptr(b)).value_or("") != "level") {
        *why = "Stats.dat's rows do not read (row 0 is not \"level\")";
        return false;
    }
    const std::uint64_t count = (e - b) / o::kStatsRowSize;
    ids_.reserve(count);
    names_.reserve(count);
    for (std::uint64_t i = 0; i < count; ++i) {
        names_.push_back(read_wcstr(read_ptr(b + i * o::kStatsRowSize), 256).value_or(""));
        if (!names_.back().empty()) {
            ids_.emplace(names_.back(), static_cast<std::int32_t>(i + 1));
        }
    }
    rows_ = b;
    return true;
}

std::int32_t StatIds::id_of_row(uintptr_t row) const {
    if (row < rows_ || (row - rows_) % o::kStatsRowSize != 0 ||
        (row - rows_) / o::kStatsRowSize >= names_.size()) {
        return 0;
    }
    return static_cast<std::int32_t>((row - rows_) / o::kStatsRowSize + 1);
}

std::string StatIds::name(std::int32_t id) const {
    if (id < 1 || static_cast<std::size_t>(id) > names_.size() || names_[id - 1].empty()) {
        return "#" + std::to_string(id);
    }
    return names_[id - 1];
}

std::int32_t StatIds::id(std::string_view name) const {
    const auto it = ids_.find(std::string(name));
    return it != ids_.end() ? it->second : 0;
}

std::int32_t stat_value(uintptr_t c, std::int32_t id) {
    for (int depth = 0; c != 0 && depth < 8; ++depth) {
        const std::uint32_t vt = vt_rva(c);
        std::optional<std::int32_t> v;
        if (vt == o::kVtStatOverlay) {
            v = find(read_ptr(c + o::kStatOverlayPairs), read_ptr(c + o::kStatOverlayPairs + 8), 8,
                     4, id);
            c = read_ptr(c + o::kStatOverlayParent);
        } else if (vt == o::kVtStatContainer) {
            v = find(read_ptr(c + o::kStatEntries), read_ptr(c + o::kStatEntries + 8),
                     o::kStatEntrySize, o::kStatEntryValue, id);
            c = read_ptr(c + o::kStatParent);
        } else {
            return 0;
        }
        if (v) {
            return *v;
        }
    }
    return 0;
}

}  // namespace poe2::game
