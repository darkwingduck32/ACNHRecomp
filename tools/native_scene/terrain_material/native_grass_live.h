#pragma once

#include "grass_scene.h"
#include "live_render.h"

#include <algorithm>
#include <windows.h>

namespace native_grass {

inline bool copy_scene_value(void* destination, uint64_t address, size_t size) {
    SIZE_T copied = 0;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address),
                             destination, size, &copied) && copied == size;
}

inline std::optional<NativeSceneLiveGrass> read(uint64_t base) {
    const auto projection = read_projection(outdoor_scene(base, copy_scene_value), copy_scene_value);
    if (!projection) return std::nullopt;

    // Scale.xy and bias.zw from the authored zero-rotation Maya texture SRTs.
    NativeSceneLiveGrass grass{{}, {}, {1.0f, 1.0f, 0.0f, 0.0f}, {0.2f, 0.2f, 0.0f, 0.8f}, projection->season};
    std::copy_n(projection->rows.begin(), 4, grass.project_u);
    std::copy_n(projection->rows.begin() + 4, 4, grass.project_v);
    return grass;
}

inline std::optional<float> read_edge_ratio(uint64_t base) {
    const auto scene = outdoor_scene(base, copy_scene_value);
    float ratio{};
    if (!scene || !copy_scene_value(&ratio, scene + 0x39c, sizeof(ratio)) || !(ratio >= 0 && ratio <= 1))
        return std::nullopt;
    return ratio;
}

}  // namespace native_grass
