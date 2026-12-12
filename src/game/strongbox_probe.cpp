#include "game/strongbox_probe.hpp"

#include "base/event_log.hpp"
#include "game/memory.hpp"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <format>

namespace poe2::game {
namespace {

using std::uintptr_t;

// Of each component: its layouts are not known, so this much of what follows.
constexpr std::size_t kBytes = 0x180;
// The entity's own fields.
constexpr std::size_t kEntityBytes = 0x100;
constexpr double kLogEvery = 1.0;
constexpr std::size_t kMaxWords = 64;

double now_s() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

std::vector<std::uint8_t> bytes_at(uintptr_t at, std::size_t n) {
    std::vector<std::uint8_t> out(n, 0);
    // Word by word: a component near the end of its page reads up to there.
    for (std::size_t i = 0; i < n; i += 8) {
        read_bytes(at + i, out.data() + i, 8);
    }
    return out;
}

std::string hex_bytes(const std::vector<std::uint8_t>& b) {
    std::string out;
    out.reserve(b.size() * 2);
    for (const std::uint8_t x : b) {
        out += std::format("{:02x}", x);
    }
    return out;
}

bool is_strongbox_path(std::string path) {
    std::ranges::transform(path, path.begin(), [](char c) {
        return static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    });
    return path.find("strongbox") != std::string::npos;
}

}  // namespace

void StrongboxProbe::see(ComponentIndex& index, std::uint32_t id, uintptr_t entity, bool active) {
    const auto key = std::pair{id, entity};
    if (not_boxes_.contains(key)) {
        return;
    }
    auto it = boxes_.find(key);
    if (it == boxes_.end()) {
        std::string path;
        if ((index.find(entity, "Chest") == 0 && index.find(entity, "MinimapIcon") == 0) ||
            !is_strongbox_path(path = object_path(entity))) {
            not_boxes_.emplace(key, true);
            return;
        }
        Box box;
        box.path = path;
        box.active = active;
        const double t = now_s();
        box.parts.push_back({"entity", entity, bytes_at(entity, kEntityBytes), t});
        std::string parts = "[";
        parts += std::format("{{\"name\":\"entity\",\"bytes\":\"{}\"}}", hex_bytes(box.parts[0].logged));
        if (const auto comps = components(entity)) {
            for (const auto& c : *comps) {
                box.parts.push_back({c.name, c.component, bytes_at(c.component, kBytes), t});
                parts += std::format(",{{\"name\":\"{}\",\"vt\":\"0x{:x}\",\"bytes\":\"{}\"}}", c.name,
                                     vt_rva(c.component), hex_bytes(box.parts.back().logged));
            }
        }
        parts += "]";
        auto e = events().event("strongbox");
        e.add("id", id).hex("entity", entity).add("path", path).add("active", active);
        e.raw("parts", parts);
        events().write(std::move(e));
        it = boxes_.emplace(key, std::move(box)).first;
    }
    Box& box = it->second;
    box.seen = true;
    if (box.active != active) {
        box.active = active;
        auto e = events().event("strongbox_map");
        e.add("id", id).add("active", active);
        events().write(std::move(e));
    }
    const double t = now_s();
    for (Part& p : box.parts) {
        if (t - p.logged_at < kLogEvery) {
            continue;
        }
        const auto now = bytes_at(p.at, p.logged.size());
        if (now == p.logged) {
            continue;
        }
        std::string words = "[";
        std::size_t n = 0;
        for (std::size_t o = 0; o + 4 <= now.size(); o += 4) {
            std::uint32_t a = 0;
            std::uint32_t b = 0;
            std::memcpy(&a, p.logged.data() + o, 4);
            std::memcpy(&b, now.data() + o, 4);
            if (a != b && n++ < kMaxWords) {
                words += std::format("{}[\"0x{:x}\",\"0x{:x}\",\"0x{:x}\"]", n > 1 ? "," : "", o, a, b);
            }
        }
        words += "]";
        auto e = events().event("strongbox_change");
        e.add("id", id).add("part", p.name).add("words", static_cast<std::uint64_t>(n));
        e.raw("changed", words);
        events().write(std::move(e));
        p.logged = now;
        p.logged_at = t;
    }
}

void StrongboxProbe::done() {
    for (auto it = boxes_.begin(); it != boxes_.end();) {
        if (!it->second.seen) {
            auto e = events().event("strongbox_map");
            e.add("id", it->first.first).add("gone", true);
            events().write(std::move(e));
            it = boxes_.erase(it);
        } else {
            it->second.seen = false;
            ++it;
        }
    }
}

void StrongboxProbe::clear() {
    boxes_.clear();
    not_boxes_.clear();
}

}  // namespace poe2::game
