#pragma once

#include "../ocean_waves.h"

#include <cstdint>
#include <optional>

namespace native_scene {

template<class Reader>
std::optional<OceanWaves> read_ocean_waves(uint64_t scene, const Reader& read) {
    // The two adjacent source blocks at scene+0x41c feed Park Common[29..36].
    // The opaque and blended sea variants use the same evaluated transforms.
    std::array<std::array<float, 4>, 8> common{};
    if (!scene || !read(common.data(), scene + 0x41c, sizeof common)) return {};
    const OceanWaves waves{{
        {{common[1][0], common[1][1]}, {common[0][2], common[0][3]}, {common[4][0], common[4][1]}, common[1][2]},
        {{common[2][0], common[2][1]}, {common[3][2], common[3][3]}, {common[6][0], common[6][1]}, common[2][2]},
    }};
    return valid_ocean_waves(waves) ? std::optional{waves} : std::nullopt;
}

} // namespace native_scene
