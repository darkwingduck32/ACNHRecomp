#pragma once

#include <array>
#include <string_view>

namespace native_scene::field_material_tint {

// Field structures whose game code overwrites one Park TEV color at runtime with the island's airport
// color. The producer reads the live parameter and sends its RGB as the instance color; the viewer
// applies it to the tinted sections and keeps the other sections of the model untinted.
struct Profile {
    std::string_view model, material, parameter;
};

// StrcPlaneA00 draws mPlane with 8fd3c4f2e0249eda: albedo times mix(const_color1, const_color0, AlbGry).
// StrcAirPortA00 draws mWall with 80026a8fbed1b81a: albedo times mix(const_color1, const_color0, vertex red).
inline constexpr std::array profiles{Profile{"StrcPlaneA00", "mPlane", "const_color1"},
                                     Profile{"StrcAirPortA00", "mWall", "const_color0"}};

inline constexpr const Profile* profile(std::string_view model) {
    for (const auto& entry : profiles)
        if (entry.model == model) return &entry;
    return nullptr;
}

}  // namespace native_scene::field_material_tint
