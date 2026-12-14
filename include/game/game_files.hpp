#pragma once

// The game's files (docs/game/data.md "File system"): one read as the game
// reads it (file_open_read_all into its stream buffer), and files of our own
// served in their stead under kOwnFiles: whatever opens a path there (a
// control's load_ui_file, an include in a .ui file) reads our text.

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace poe2::game {

struct FileSites {
    std::uintptr_t open_read_all = 0;   // file_open_read_all
    std::uintptr_t streambuf_ctor = 0;  // file_streambuf_ctor
};
// Found by pattern once; null with `why` when one is not.
[[nodiscard]] const FileSites* file_sites(std::string* why);

// Where our own files are.
inline constexpr std::wstring_view kOwnFiles = L"Metadata/UI/poe2-re/";

// Any thread: `path` (under kOwnFiles) reads `text` from now on.
void serve_file(std::wstring path, std::wstring text);

// In file_open_read_all's hook (any thread), before the game's: when `path`
// is one of ours, the stream buffer is filled with its text as the game
// fills it, and the game's is not to run (true).
[[nodiscard]] bool serve_read(std::uintptr_t streambuf, std::wstring_view path);

// A game file's text (UTF-16, as the game reads it: a BOM skipped) through
// `read_all`, file_open_read_all or its hook's trampoline; nothing when the
// game has no such file.
[[nodiscard]] std::optional<std::wstring> read_game_text(const FileSites& s,
                                                         std::uintptr_t read_all,
                                                         std::wstring_view path);

}  // namespace poe2::game
