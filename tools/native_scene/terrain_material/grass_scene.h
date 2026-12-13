#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <optional>

namespace native_grass {

struct SceneProjection {
    std::array<float, 8> rows;
    float season;
};

template<class Reader>
inline uint64_t outdoor_scene(uint64_t base, const Reader& read) {
    const auto pointer = [&](uint64_t location) {
        uint64_t result = 0;
        return location && read(&result, location, sizeof result) ? result : uint64_t{0};
    };
    if (!base) return 0;
    const uint64_t slot = pointer(base + 0x4ab2200);
    const uint64_t services = pointer(slot);
    const uint64_t scene_map = services ? pointer(services + 0x50) : 0;
    return scene_map ? pointer(scene_map + 0x88) : 0;
}

template<class Reader>
inline std::optional<SceneProjection> read_projection(uint64_t scene, const Reader& read) {
    SceneProjection projection{};
    // FieldUnitModelMgr writes the two world projection rows at 0x146937c/0x1469388.
    // The normalized local calendar coordinate is written at 0x153e2e0.
    if (!scene || !read(projection.rows.data(), scene + 0x4c0, sizeof projection.rows) ||
        !read(&projection.season, scene + 0x598, sizeof projection.season))
        return std::nullopt;
    if (!(projection.season >= 0.0f && projection.season <= 1.0f)) return std::nullopt;
    for (float value : projection.rows)
        if (!std::isfinite(value)) return std::nullopt;
    return projection;
}

}  // namespace native_grass
