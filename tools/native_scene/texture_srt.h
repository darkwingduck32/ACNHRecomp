#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>

namespace native_scene {

struct TextureSrt {
    uint32_t mode;
    float scale_u, scale_v, angle, translate_u, translate_v;
};
static_assert(sizeof(TextureSrt) == 24);

inline std::optional<std::array<float, 4>> axis_aligned_texture_transform(const TextureSrt& srt) {
    // BFRES Maya coordinates scale the translation and put the V origin at the top.
    if (srt.mode != 0 || srt.angle != 0) return {};
    const std::array transform{srt.scale_u, srt.scale_v, -srt.scale_u * srt.translate_u,
                               1.0f - srt.scale_v + srt.scale_v * srt.translate_v};
    if (!std::ranges::all_of(transform, [](float value) { return std::isfinite(value); })) return {};
    return transform;
}

}  // namespace native_scene
