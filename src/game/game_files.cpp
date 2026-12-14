#include "game/game_files.hpp"

#include "game/offsets.hpp"
#include "game/pattern.hpp"

#include <cstring>
#include <list>
#include <map>
#include <mutex>

namespace poe2::game {
namespace {

using std::uintptr_t;
namespace o = off;

// file_open_read_all's path: a wstring_view.
struct PathView {
    const wchar_t* data;
    std::size_t size;
};
using ReadAllFn = void (*)(void* streambuf, PathView* path, char raw, char no_throw);
using CtorFn = void* (*)(void* streambuf);
using DtorFn = void* (*)(void* streambuf, unsigned flags);

std::mutex g_mutex;
// Every text served, never freed while the overlay is up: a stream buffer
// the game filled points into one until its lexer has copied it.
std::list<std::wstring> g_texts;
std::map<std::wstring, const std::wstring*, std::less<>> g_files;

template <typename T>
T& at(uintptr_t base, std::uint32_t off) {
    return *reinterpret_cast<T*>(base + off);
}

}  // namespace

const FileSites* file_sites(std::string* why) {
    static std::optional<FileSites> found;
    static std::mutex m;
    std::lock_guard lock(m);
    if (found) {
        return &*found;
    }
    FileSites s;
    std::string w;
    const auto site = find_unique(o::kFileOpenReadAllSiteAob, &w);
    if (!site) {
        *why += "file_open_read_all's call: " + w + "; ";
        return nullptr;
    }
    const auto target =
        rip_target(*site + o::kFileOpenReadAllSiteCall, o::kCallDisp, o::kCallLen);
    const auto ctor = find_unique(o::kFileStreamBufCtorAob, &w);
    if (!target || !ctor) {
        *why += target ? "file_streambuf_ctor: " + w + "; " : "file_open_read_all's call: unreadable; ";
        return nullptr;
    }
    s.open_read_all = *target;
    s.streambuf_ctor = *ctor;
    found = s;
    return &*found;
}

void serve_file(std::wstring path, std::wstring text) {
    std::lock_guard lock(g_mutex);
    g_texts.push_back(std::move(text));
    g_files[std::move(path)] = &g_texts.back();
}

bool serve_read(uintptr_t streambuf, std::wstring_view path) {
    if (!path.starts_with(kOwnFiles)) {
        return false;
    }
    const std::wstring* text = nullptr;
    {
        std::lock_guard lock(g_mutex);
        const auto it = g_files.find(path);
        if (it == g_files.end()) {
            return false;  // the game's own "not found"
        }
        text = it->second;
    }
    // As file_open_read_all leaves a file it found, a BOM skipped.
    auto* begin = const_cast<wchar_t*>(text->data());
    auto* end = begin + text->size();
    at<std::uint8_t>(streambuf, o::kStreamBufFound) = 1;
    at<wchar_t*>(streambuf, o::kStreamBufStart) = begin;
    at<wchar_t*>(streambuf, o::kStreamBufText) = begin;
    at<wchar_t*>(streambuf, o::kStreamBufEnd) = end;
    *at<wchar_t**>(streambuf, o::kStreamBufGetFirst) = begin;
    *at<wchar_t**>(streambuf, o::kStreamBufGetNext) = begin;
    *at<std::int32_t*>(streambuf, o::kStreamBufGetCount) = static_cast<std::int32_t>(text->size());
    return true;
}

std::optional<std::wstring> read_game_text(const FileSites& s, uintptr_t read_all,
                                           std::wstring_view path) {
    alignas(16) std::uint8_t buf[o::kFileStreamBufSize] = {};
    const auto sb = reinterpret_cast<uintptr_t>(buf);
    reinterpret_cast<CtorFn>(s.streambuf_ctor)(buf);
    PathView view{path.data(), path.size()};
    reinterpret_cast<ReadAllFn>(read_all)(buf, &view, 0, 1);
    std::optional<std::wstring> out;
    if (at<std::uint8_t>(sb, o::kStreamBufFound) != 0) {
        const wchar_t* text = at<const wchar_t*>(sb, o::kStreamBufText);
        const wchar_t* end = at<const wchar_t*>(sb, o::kStreamBufEnd);
        out.emplace(text, static_cast<std::size_t>(end - text));
    }
    const auto dtor = reinterpret_cast<DtorFn>(at<void**>(sb, 0)[0]);
    dtor(buf, 0);
    return out;
}

}  // namespace poe2::game
