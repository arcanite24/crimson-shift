#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace crimson::ui {

// Encodes 8-bit RGB or RGBA pixels into an uncompressed/deflated 8-bit RGB PNG.
std::vector<uint8_t> EncodePng(const uint8_t* pixels, uint32_t width, uint32_t height,
                               size_t stride, uint32_t bytes_per_pixel = 4u);

}  // namespace crimson::ui
