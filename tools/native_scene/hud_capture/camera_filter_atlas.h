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

inline constexpr unsigned plate_first_row = 624, lut_extent = 8, lut_first_row = 632;
inline constexpr unsigned width = 580, height = lut_first_row + lut_extent * recipes.size();
inline constexpr layout_atlas::Cell grain{1, 1, 256, 256}, vignette{259, 1, 320, 180};
inline constexpr layout_atlas::Cell film_grain{1, 259, 256, 256}, antique_vignette{259, 259, 320, 180};
inline constexpr layout_atlas::Cell soft_glow{259, 441, 320, 180};
inline constexpr std::array plates{
    std::string_view("P_FilterSoft_00"), std::string_view("P_FilterSoft_01"),
    std::string_view("P_FilterFilm_00"), std::string_view("P_FilterFilm_01"),
    std::string_view("P_FilterAntique_00"), std::string_view("P_FilterAntique_01"),
};
inline constexpr std::array artwork{
    layout_atlas::Artwork{"CameraGuide", "CameraFilterMono00^w", grain},
    layout_atlas::Artwork{"CameraGuide", "CameraFilterMono01^w", vignette},
    layout_atlas::Artwork{"CameraGuide", "CameraFilterFilm00^o", film_grain},
    layout_atlas::Artwork{"CameraGuide", "CameraFilterFilm01^o", antique_vignette},
    layout_atlas::Artwork{"CameraGuide", "CameraFilterSoft00^t", soft_glow},
};

} // namespace native_scene::camera_filter_atlas
