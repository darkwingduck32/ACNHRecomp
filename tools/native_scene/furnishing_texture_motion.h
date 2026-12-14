#pragma once

#include "texture_srt.h"

#include <array>
#include <cstdint>
#include <string_view>

namespace native_scene {

enum class FurnishingUvMotion : uint32_t { none, axis_aligned, uniform_rotation };

struct FurnishingTextureMotionProfile {
    std::string_view model, section, material;
    uint16_t bones, shapes, shape;
    FurnishingUvMotion motion;
    bool cutout{};
};

inline constexpr std::array furnishing_texture_motion_profiles{
    FurnishingTextureMotionProfile{"FtrRunningmachine", "rubbermat_low__mMat", "mMat", 1, 2, 1,
                                   FurnishingUvMotion::axis_aligned},
    FurnishingTextureMotionProfile{"FtrWashingmachineDrum", "Door__mWindow", "mWindow", 2, 3, 0,
                                   FurnishingUvMotion::uniform_rotation},
    FurnishingTextureMotionProfile{"FtrBeltconveyor", "Beltconveyor_low__mBody", "mBody", 1, 2, 0,
                                   FurnishingUvMotion::axis_aligned},
    FurnishingTextureMotionProfile{"FtrFactorydetector", "BeltConveyor01_low__mBody", "mBody", 4, 3, 0,
                                   FurnishingUvMotion::axis_aligned},
    FurnishingTextureMotionProfile{"FtrChainsaw", "Chain_low__mBody", "mBody", 3, 2, 1,
                                   FurnishingUvMotion::axis_aligned, true},
    FurnishingTextureMotionProfile{"FtrBambooSomen", "Somen_low__mSomen", "mSomen", 1, 3, 1,
                                   FurnishingUvMotion::axis_aligned, true},
};

inline constexpr std::array furnishing_rgb_emission_materials{
    std::string_view("mLight"), std::string_view("mBody"), std::string_view("mReBody"),
    std::string_view("mDisplay"), std::string_view("mMonitor"),
};

inline constexpr std::array<float, 4> identity_furnishing_uv(FurnishingUvMotion motion) {
    return {1.f, motion == FurnishingUvMotion::axis_aligned ? 1.f : 0.f, 0.f, 0.f};
}

inline std::optional<std::array<float, 4>> furnishing_uv_transform(const TextureSrt& srt,
                                                                   FurnishingUvMotion motion) {
    if (motion == FurnishingUvMotion::axis_aligned) return axis_aligned_texture_transform(srt);
    if (motion != FurnishingUvMotion::uniform_rotation || srt.mode != 0 || srt.scale_u != srt.scale_v ||
        !std::isfinite(srt.angle)) return {};
    const float cosine = std::cos(srt.angle), sine = std::sin(srt.angle), scale = srt.scale_u;
    // Stock Maya UV rotation pivots around the image center with V measured from the top.
    const std::array transform{scale * cosine, scale * sine,
        scale * (.5f - .5f * (cosine + sine) - srt.translate_u),
        1.f + scale * (-.5f - .5f * (cosine - sine) + srt.translate_v)};
    if (!std::ranges::all_of(transform, [](float value) { return std::isfinite(value); })) return {};
    return transform;
}

inline constexpr const FurnishingTextureMotionProfile* furnishing_texture_motion_profile(std::string_view model) {
    for (const auto& profile : furnishing_texture_motion_profiles)
        if (profile.model == model) return &profile;
    return nullptr;
}

}
