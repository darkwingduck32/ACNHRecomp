#pragma once

#include "vr_moon.h"
#include "../snapshot.h"

namespace native_scene {

struct VrMoonAsset {
    Mesh mesh;
    std::array<Texture, vr_moon_fixed.size() + vr_moon_phase_count> textures;
    std::array<uint64_t, vr_moon_fixed.size() + vr_moon_phase_count> texture_keys;
};

} // namespace native_scene
