#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>

#include "../texture_srt.h"

namespace native_scene {

inline constexpr std::string_view vr_moon_model = "VRMoon";
inline constexpr std::string_view vr_moon_shape = "VRMoon__mVRMoon";
inline constexpr std::array<std::string_view, 3> vr_moon_fixed{"mVRMoon_Alb", "mVRMoon_OP", "mVRMoon_Emi"};
inline constexpr size_t vr_moon_phase_count = 30;

struct VrMoonState {
    using Row = std::array<float, 4>;
    using Transform = std::array<Row, 3>;
    using Uv = std::array<Row, 2>;
    std::array<uint64_t, 4> texture_keys;
    Transform transform;
    Uv uv;
    float emission, force_alpha, prepass_alpha, fill_ratio;
    Row fill_color;
    float scatter_start, scatter_range;

    bool operator==(const VrMoonState&) const = default;
};
static_assert(sizeof(VrMoonState) == 152);

inline std::optional<VrMoonState::Uv> vr_moon_texture_transform(const TextureSrt& srt) {
    if (srt.mode != 0 || !std::isfinite(srt.angle)) return {};
    const float cosine = std::cos(srt.angle), sine = std::sin(srt.angle);
    // Maya's texture origin is top-left and the authored rotation pivots about the image center.
    return VrMoonState::Uv{{
        {srt.scale_u * cosine, srt.scale_u * sine, srt.scale_u * (.5f - .5f * (cosine + sine) - srt.translate_u), 0.f},
        {-srt.scale_v * sine, srt.scale_v * cosine, 1.f + srt.scale_v * (-.5f - .5f * (cosine - sine) + srt.translate_v), 0.f},
    }};
}

inline std::optional<VrMoonState::Transform> vr_moon_billboard(const VrMoonState::Transform& root,
                                                              const std::array<float, 16>& camera) {
    // The authored view-facing root keeps its evaluated translation and scale.
    const std::array<size_t, 3> camera_rows{0, 4, 12};
    const std::array<float, 3> camera_sign{1.f, -1.f, -1.f};
    auto model = root;
    for (size_t axis = 0; axis < camera_rows.size(); ++axis) {
        const auto* basis = camera.data() + camera_rows[axis];
        const float basis_length = std::hypot(basis[0], basis[1], basis[2]);
        const float scale = std::hypot(root[0][axis], root[1][axis], root[2][axis]);
        if (!(scale > 0.f) || !(basis_length > 0.f) || !std::isfinite(scale) || !std::isfinite(basis_length)) return {};
        for (size_t row = 0; row < model.size(); ++row)
            model[row][axis] = scale * ((camera_sign[axis] * basis[row]) / basis_length);
    }
    return model;
}

inline bool valid_vr_moon(const VrMoonState& moon) {
    const auto finite = [](const auto& values) {
        return std::ranges::all_of(values, [](float v) { return std::isfinite(v); });
    };
    const auto unit = [](float v) { return v >= 0.f && v <= 1.f; };
    return std::ranges::all_of(moon.texture_keys, [](uint64_t key) { return key != 0; }) &&
           std::ranges::all_of(moon.transform, finite) && std::ranges::all_of(moon.uv, finite) && finite(moon.fill_color) &&
           std::isfinite(moon.emission) && moon.emission >= 0.f &&
           unit(moon.force_alpha) && unit(moon.prepass_alpha) && unit(moon.fill_ratio) &&
           std::isfinite(moon.scatter_start) && std::isfinite(moon.scatter_range) && moon.scatter_range > 0.f;
}

} // namespace native_scene
