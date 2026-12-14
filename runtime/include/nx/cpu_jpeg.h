#pragma once

#include <cstdint>

namespace nx {

// Observe pixels only while the game's successful CPU decode buffer is valid.
using CpuJpegObserver = void (*)(uint64_t return_address, const uint8_t* rgba, uint32_t width,
                                uint32_t height, uint64_t row_stride);
void set_cpu_jpeg_observer(CpuJpegObserver observer);

}
