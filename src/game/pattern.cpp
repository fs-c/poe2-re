#include "game/pattern.hpp"

#include "game/image.hpp"
#include "game/memory.hpp"
#include "host/crash.hpp"

#include <cstring>

namespace poe2::game {
namespace {

int nibble(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

struct Scan {
    const BytePattern* pattern;
    const std::uint8_t* data;
    std::size_t size;
    std::vector<std::size_t>* hits;
};

void scan_run(Scan* s) {
    *s->hits = s->pattern->find_all(s->data, s->size);
}

bool scan_seh(Scan* s) {
    __try {
        scan_run(s);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

}  // namespace

std::optional<BytePattern> BytePattern::parse(std::string_view text) {
    BytePattern p;
    std::size_t i = 0;
    while (i < text.size()) {
        if (text[i] == ' ') {
            ++i;
            continue;
        }
        if (text[i] == '?') {
            i += i + 1 < text.size() && text[i + 1] == '?' ? 2 : 1;
            p.bytes_.push_back(0);
            p.wild_.push_back(true);
            continue;
        }
        if (i + 1 >= text.size() || nibble(text[i]) < 0 || nibble(text[i + 1]) < 0) {
            return std::nullopt;
        }
        p.bytes_.push_back(static_cast<std::uint8_t>(nibble(text[i]) * 16 + nibble(text[i + 1])));
        p.wild_.push_back(false);
        i += 2;
    }
    // The anchor: the first byte that is not a wildcard and not one of the
    // commonest in x64 code (REX.W, 0x00, 0xFF), else the first fixed one.
    bool found = false;
    for (std::size_t k = 0; k < p.bytes_.size(); ++k) {
        if (p.wild_[k]) {
            continue;
        }
        const std::uint8_t b = p.bytes_[k];
        const bool common = b == 0x48 || b == 0x00 || b == 0xFF || b == 0x8B || b == 0x89;
        if (!found || !common) {
            p.anchor_ = k;
            found = true;
            if (!common) {
                break;
            }
        }
    }
    if (!found) {
        return std::nullopt;
    }
    return p;
}

std::vector<std::size_t> BytePattern::find_all(const std::uint8_t* data, std::size_t size) const {
    std::vector<std::size_t> hits;
    const std::size_t n = bytes_.size();
    if (size < n) {
        return hits;
    }
    const std::uint8_t a = bytes_[anchor_];
    // The anchor at `p`: the match would start at p - anchor_.
    const std::uint8_t* p = data + anchor_;
    const std::uint8_t* const last = data + (size - n) + anchor_;
    while (p <= last) {
        p = static_cast<const std::uint8_t*>(
            std::memchr(p, a, static_cast<std::size_t>(last - p) + 1));
        if (p == nullptr) {
            break;
        }
        const std::uint8_t* start = p - anchor_;
        bool match = true;
        for (std::size_t k = 0; k < n && match; ++k) {
            match = wild_[k] || start[k] == bytes_[k];
        }
        if (match) {
            hits.push_back(static_cast<std::size_t>(start - data));
        }
        ++p;
    }
    return hits;
}

std::optional<std::uintptr_t> find_unique(std::string_view aob, std::string* why) {
    const auto pattern = BytePattern::parse(aob);
    if (!pattern) {
        *why = "not a pattern";
        return std::nullopt;
    }
    const Image& img = image();
    if (img.base == 0 || img.text_size == 0) {
        *why = "the game's image is not known";
        return std::nullopt;
    }
    std::vector<std::size_t> hits;
    Scan s{&*pattern, reinterpret_cast<const std::uint8_t*>(img.base + img.text_rva), img.text_size,
           &hits};
    crash_probe_enter();
    const bool ok = scan_seh(&s);
    crash_probe_leave();
    if (!ok) {
        *why = "reading .text faulted";
        return std::nullopt;
    }
    if (hits.size() != 1) {
        *why = hits.empty() ? "no match" : std::to_string(hits.size()) + " matches";
        return std::nullopt;
    }
    return img.base + img.text_rva + hits[0];
}

std::optional<std::uintptr_t> rip_target(std::uintptr_t insn,
                                         std::uint32_t disp_off,
                                         std::uint32_t length) {
    const auto disp = read<std::int32_t>(insn + disp_off);
    if (!disp) {
        return std::nullopt;
    }
    return static_cast<std::uintptr_t>(static_cast<std::intptr_t>(insn + length) + *disp);
}

}  // namespace poe2::game
