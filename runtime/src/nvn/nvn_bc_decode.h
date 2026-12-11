#pragma once

#include <cstdint>

namespace nx::nvn {

// CPU decoder for supported NVN BC formats. Writes tightly packed R8, RG8 or
// RGBA8 depending on the format.
uint32_t bc_decoded_bytes(uint32_t nvn_format);
void bc_decode(uint32_t nvn_format, const uint8_t* blocks, uint32_t width, uint32_t height, uint32_t slices,
               uint8_t* out);

}  // namespace nx::nvn
