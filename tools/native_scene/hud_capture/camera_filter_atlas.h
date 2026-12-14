#pragma once

#include "layout_atlas.h"

#include <array>
#include <cstdint>

namespace native_scene::camera_filter_atlas {

// A world filter marker rather than a Camera control sprite.
inline constexpr uint32_t monochrome = 0x77000000;
inline constexpr unsigned width = 580, height = 258;
inline constexpr layout_atlas::Cell grain{1, 1, 256, 256}, vignette{259, 1, 320, 180};
inline constexpr std::array artwork{
    layout_atlas::Artwork{"CameraGuide", "CameraFilterMono00^w", grain},
    layout_atlas::Artwork{"CameraGuide", "CameraFilterMono01^w", vignette},
};

} // namespace native_scene::camera_filter_atlas
