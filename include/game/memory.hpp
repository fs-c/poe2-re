#pragma once

// Reading the game's memory from inside the process: every read may fault
// (an object freed, a pointer that was never one), so each is guarded and
// says whether it worked. Faults caught here are expected (a crash probe,
// host/crash.hpp) and are not recorded as crashes.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>

namespace poe2::game {

// `n` bytes at `address` into `out`. False when they cannot be read.
bool read_bytes(std::uintptr_t address, void* out, std::size_t n);

template <typename T>
[[nodiscard]] std::optional<T> read(std::uintptr_t address) {
    static_assert(std::is_trivially_copyable_v<T>);
    T v{};
    if (address == 0 || !read_bytes(address, &v, sizeof(T))) {
        return std::nullopt;
    }
    return v;
}

// A pointer at `address`: 0 when it cannot be read, or is null.
[[nodiscard]] std::uintptr_t read_ptr(std::uintptr_t address);

// UTF-16 to UTF-8 and back (the game's strings are UTF-16).
[[nodiscard]] std::string utf8(std::wstring_view w);
[[nodiscard]] std::wstring utf16(std::string_view s);

// An MSVC std::wstring at `address` (16 bytes inline while its capacity is
// under 8, else a pointer; size at +0x10, capacity at +0x18), as UTF-8.
// Nothing when it cannot be read or is longer than `max` characters.
[[nodiscard]] std::optional<std::string> read_wstring(std::uintptr_t address,
                                                      std::size_t max = 512);
// A NUL-terminated string at `address`, UTF-16 or 8-bit, as UTF-8; nothing
// when it cannot be read or has no NUL within `max` characters.
[[nodiscard]] std::optional<std::string> read_wcstr(std::uintptr_t address, std::size_t max = 256);
[[nodiscard]] std::optional<std::string> read_cstr(std::uintptr_t address, std::size_t max = 256);

}  // namespace poe2::game
