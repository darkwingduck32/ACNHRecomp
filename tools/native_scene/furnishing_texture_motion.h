#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace native_scene {

struct FurnishingTextureMotionProfile {
    std::string_view model, section, material;
    uint16_t shapes, shape;
};

inline constexpr std::array furnishing_texture_motion_profiles{
    FurnishingTextureMotionProfile{"FtrRunningmachine", "rubbermat_low__mMat", "mMat", 2, 1},
};

inline constexpr std::array<float, 4> identity_furnishing_uv{1.f, 1.f, 0.f, 0.f};

inline constexpr const FurnishingTextureMotionProfile* furnishing_texture_motion_profile(std::string_view model) {
    for (const auto& profile : furnishing_texture_motion_profiles)
        if (profile.model == model) return &profile;
    return nullptr;
}

}
