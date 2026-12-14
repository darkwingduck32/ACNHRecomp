#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string_view>

namespace native_ao {

enum class GaussianAxis : uint32_t { horizontal, vertical };

inline constexpr std::string_view horizontal_vertex = "b3a02f03c8874768";
inline constexpr std::string_view horizontal_fragment = "39544c79f3e81789";
inline constexpr std::string_view vertical_vertex = "de184a02baa035c2";
inline constexpr std::string_view vertical_fragment = "697445f325dae0bb";

inline std::optional<GaussianAxis> gaussian_axis(uint64_t raw, uint64_t scratch, uint64_t destination,
                                                 std::string_view vertex, std::string_view fragment) {
    if (!raw || !scratch || raw == scratch) return std::nullopt;
    if (destination == scratch && vertex == horizontal_vertex && fragment == horizontal_fragment)
        return GaussianAxis::horizontal;
    if (destination == raw && vertex == vertical_vertex && fragment == vertical_fragment)
        return GaussianAxis::vertical;
    return std::nullopt;
}

inline bool gaussian_sampler(const auto& sampler) {
    return sampler.min_filter == 5 && sampler.mag_filter == 1 &&
           std::ranges::all_of(sampler.wrap, [](uint32_t mode) { return mode == 7; }) &&
           sampler.compare_mode == 0 && sampler.compare_func == 1 && sampler.reduction == 0 &&
           sampler.lod_min == 0 && sampler.lod_max == 0 && sampler.lod_bias == 0 && sampler.max_anisotropy == 1;
}

inline constexpr uint32_t gaussian_mask(GaussianAxis axis) {
    return axis == GaussianAxis::horizontal ? 7u : 6u;
}

}  // namespace native_ao
