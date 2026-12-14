#include "game/memory.hpp"

#include "host/crash.hpp"

#include <cstring>
#include <string_view>

namespace poe2::game {
namespace {

// Called through a pointer the compiler cannot see through: clang keeps a
// __try only around calls that may raise, and drops it (and inlines the copy
// unguarded) around a memcpy it knows.
void* (*volatile g_copy)(void*, const void*, std::size_t) = std::memcpy;

bool copy_seh(std::uintptr_t address, void* out, std::size_t n) {
    __try {
        g_copy(out, reinterpret_cast<const void*>(address), n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

template <typename Char>
std::optional<std::basic_string<Char>> read_terminated(std::uintptr_t address, std::size_t max) {
    std::basic_string<Char> out;
    Char chunk[32];
    while (out.size() < max) {
        if (address == 0 || !read_bytes(address, chunk, sizeof(chunk))) {
            // The string may end right before an unreadable page: one by one.
            for (std::size_t i = 0; i < 32 && out.size() < max; ++i) {
                const auto c = read<Char>(address + i * sizeof(Char));
                if (!c) {
                    return std::nullopt;
                }
                if (*c == 0) {
                    return out;
                }
                out.push_back(*c);
            }
            address += sizeof(chunk);
            continue;
        }
        for (const Char c : chunk) {
            if (c == 0) {
                return out;
            }
            out.push_back(c);
        }
        address += sizeof(chunk);
    }
    return std::nullopt;
}

}  // namespace

std::string utf8(std::wstring_view w) {
    if (w.empty()) {
        return {};
    }
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0,
                                      nullptr, nullptr);
    std::string out(static_cast<std::size_t>(n > 0 ? n : 0), '\0');
    if (n > 0) {
        WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), n,
                            nullptr, nullptr);
    }
    return out;
}

std::wstring utf16(std::string_view s) {
    if (s.empty()) {
        return {};
    }
    const int n =
        MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(static_cast<std::size_t>(n > 0 ? n : 0), L'\0');
    if (n > 0) {
        MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
    }
    return out;
}

bool read_bytes(std::uintptr_t address, void* out, std::size_t n) {
    crash_probe_enter();
    const bool ok = copy_seh(address, out, n);
    crash_probe_leave();
    return ok;
}

std::uintptr_t read_ptr(std::uintptr_t address) {
    return read<std::uintptr_t>(address).value_or(0);
}

std::optional<std::string> read_wstring(std::uintptr_t address, std::size_t max) {
    const auto size = read<std::uint64_t>(address + 0x10);
    const auto cap = read<std::uint64_t>(address + 0x18);
    if (!size || !cap || *size > *cap || *size > max) {
        return std::nullopt;
    }
    const std::uintptr_t data = *cap < 8 ? address : read_ptr(address);
    std::wstring w(static_cast<std::size_t>(*size), L'\0');
    if (*size != 0 && !read_bytes(data, w.data(), w.size() * sizeof(wchar_t))) {
        return std::nullopt;
    }
    return utf8(w);
}

std::optional<std::string> read_wcstr(std::uintptr_t address, std::size_t max) {
    const auto w = read_terminated<wchar_t>(address, max);
    if (!w) {
        return std::nullopt;
    }
    return utf8(*w);
}

std::optional<std::string> read_cstr(std::uintptr_t address, std::size_t max) {
    return read_terminated<char>(address, max);
}

}  // namespace poe2::game
