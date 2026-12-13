#pragma once

#include <algorithm>
#include <array>
#include <cmath>

namespace native_scene {

struct ParkProbeSkyState {
    std::array<float, 3> eye;
    std::array<float, 3> scatter_origin;
    float material_probe_gain;
    float sky_scatter_gain;

    bool operator==(const ParkProbeSkyState&) const = default;
};
static_assert(sizeof(ParkProbeSkyState) == 32);

inline bool valid_park_probe_sky(const ParkProbeSkyState& state) {
    const auto finite = [](float value) { return std::isfinite(value); };
    return std::ranges::all_of(state.eye, finite) && std::ranges::all_of(state.scatter_origin, finite) &&
           finite(state.material_probe_gain) && finite(state.sky_scatter_gain);
}

}  // namespace native_scene
