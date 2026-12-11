#pragma once

// The game's executable as loaded. Offsets into it are RVAs (address - base),
// as in the IDA database of samples/ (docs/reversing.md).

#include <cstdint>

namespace poe2::game {

struct Image {
    std::uintptr_t base = 0;
    std::uint32_t size = 0;       // SizeOfImage
    std::uint32_t timestamp = 0;  // the PE header's TimeDateStamp: the build
    std::uint32_t text_rva = 0;   // .text
    std::uint32_t text_size = 0;
};

// Read once from the process's main module (the overlay's prepare). False
// when its headers cannot be read.
bool image_init();
[[nodiscard]] const Image& image();

// The RVA of `address` when it is in the image, else 0.
[[nodiscard]] inline std::uint32_t rva(std::uintptr_t address) {
    const Image& i = image();
    return address >= i.base && address - i.base < i.size
               ? static_cast<std::uint32_t>(address - i.base)
               : 0;
}

}  // namespace poe2::game
