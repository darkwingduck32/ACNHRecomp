#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace native_scene::reaction_particles {

inline constexpr uint64_t no_binding = UINT64_MAX;
inline constexpr std::string_view sprite_model = "Mnp_Billboard";

inline constexpr bool reaction_ordinal(uint32_t ordinal) {
    return ordinal >= 0x3a7 && ordinal <= 0x400;
}

struct Emitter {
    uint32_t material;
    uint64_t primitive, primary, secondary;
    uint32_t atlas_frames{1}, ticks_per_cell{1}, atlas_delay{};
};

struct Effect {
    std::string_view name;
    uint32_t ordinal, material_count, emitter_count;
    std::array<Emitter, 6> emitters;
};

// Effect ordinals, textures and primitives from the 3.0.3 Park_Static archive.
// Multiple emitters can share the same uploaded material.
inline constexpr std::array effects{
    Effect{"Mnp_HappyFlower", 0x3c8, 1, 2, {{
        {0, 0x5f6dcea5, 0x46d2fa70, 0x2761784f},
        {0, 0x5f6dcea5, 0x46d2fa70, 0x2761784f},
    }}},
    Effect{"Mnp_HappyRipple", 0x3c9, 2, 4, {{
        {0, no_binding, 0x2041f8bc, 0x776da03e},
        {1, no_binding, 0x2041f8bc, 0x3a3f24bf},
        {0, no_binding, 0x2041f8bc, 0x776da03e},
        {1, no_binding, 0x2041f8bc, 0x3a3f24bf},
    }}},
    Effect{"Mnp_Aha", 0x3a9, 5, 1, {{
        {0, no_binding, 0x91c290f3, no_binding, 5, 2, 2},
    }}},
};

inline constexpr uint32_t materials(std::string_view name) {
    for (const auto& effect : effects)
        if (effect.name == name) return effect.material_count;
    return 0;
}

}  // namespace native_scene::reaction_particles
