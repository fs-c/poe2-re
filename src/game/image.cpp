#include "game/image.hpp"

#include "host/crash.hpp"

#include <cstring>

namespace poe2::game {
namespace {

Image g_image;

bool read_headers_seh(const std::uint8_t* base, Image* out) {
    __try {
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE) {
            return false;
        }
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE ||
            nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
            return false;
        }
        out->base = reinterpret_cast<std::uintptr_t>(base);
        out->size = nt->OptionalHeader.SizeOfImage;
        out->timestamp = nt->FileHeader.TimeDateStamp;
        const auto* sec = IMAGE_FIRST_SECTION(nt);
        for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
            if (std::memcmp(sec[i].Name, ".text", 6) == 0) {
                out->text_rva = sec[i].VirtualAddress;
                out->text_size = sec[i].Misc.VirtualSize;
            }
        }
        return out->text_size != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

}  // namespace

bool image_init() {
    if (g_image.base != 0) {
        return true;
    }
    const auto* base = reinterpret_cast<const std::uint8_t*>(GetModuleHandleW(nullptr));
    Image image;
    crash_probe_enter();
    const bool ok = base != nullptr && read_headers_seh(base, &image);
    crash_probe_leave();
    if (ok) {
        g_image = image;
    }
    return ok;
}

const Image& image() {
    return g_image;
}

}  // namespace poe2::game
