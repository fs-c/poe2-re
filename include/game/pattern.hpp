#pragma once

// Finding a known site in the game's code by its bytes (an AOB pattern),
// rather than by an RVA that moves with every patch.

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace poe2::game {

// IDA-style bytes: "48 8B 0D ?? ?? ?? ??", `??` a wildcard.
class BytePattern {
   public:
    // Nothing when `text` is not a pattern (or is only wildcards).
    static std::optional<BytePattern> parse(std::string_view text);

    // Every match in [data, data + size), as offsets.
    [[nodiscard]] std::vector<std::size_t> find_all(const std::uint8_t* data,
                                                    std::size_t size) const;

   private:
    std::vector<std::uint8_t> bytes_;
    std::vector<bool> wild_;
    std::size_t anchor_ = 0;  // a byte that is not a wildcard, searched for first
};

// The one match of `aob` in the game's .text, else nothing, `why` saying
// why (not a pattern, no match, several).
[[nodiscard]] std::optional<std::uintptr_t> find_unique(std::string_view aob, std::string* why);

// The target of the RIP-relative operand of the instruction at `insn`: its
// disp32 at `disp_off`, the instruction `length` bytes long.
[[nodiscard]] std::optional<std::uintptr_t> rip_target(std::uintptr_t insn,
                                                       std::uint32_t disp_off,
                                                       std::uint32_t length);

}  // namespace poe2::game
