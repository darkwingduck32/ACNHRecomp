#pragma once

#include "layout_atlas.h"

#include <array>
#include <cstdint>

namespace native_scene::camera_filter_atlas {

// World filter markers share the existing Camera overlay transport.
inline constexpr uint32_t marker_base = 0x77000000;
enum class Preset : uint32_t { normal, sharp, pop, soft, dramatic, film, monochrome, antique };
inline constexpr std::array recipes{
    std::string_view("beauty"), std::string_view("kawaii"), std::string_view("soft"),
    std::string_view("cross"), std::string_view("film"), std::string_view("mono"), std::string_view("sepia"),
};
constexpr bool is_marker(uint32_t slot) {
    return slot > marker_base && slot - marker_base <= recipes.size();
}

inline constexpr unsigned lut_extent = 8, lut_first_row = 258;
inline constexpr unsigned width = 580, height = lut_first_row + lut_extent * recipes.size();
inline constexpr layout_atlas::Cell grain{1, 1, 256, 256}, vignette{259, 1, 320, 180};
inline constexpr std::array artwork{
    layout_atlas::Artwork{"CameraGuide", "CameraFilterMono00^w", grain},
    layout_atlas::Artwork{"CameraGuide", "CameraFilterMono01^w", vignette},
};

} // namespace native_scene::camera_filter_atlas
