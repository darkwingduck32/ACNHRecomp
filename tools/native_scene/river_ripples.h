#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <string_view>

namespace native_scene::river_ripples {

inline constexpr uint64_t unbound = UINT64_MAX;
inline constexpr uint64_t primary_texture = 0x321eb708;
inline constexpr uint64_t noise_texture = 0x7d9a8421;
inline constexpr uint64_t pattern_texture = 0x62dcecb4;

struct Geometry {
    uint32_t index;
    uint64_t id;
    std::string_view model;
    std::string_view shape;
};

inline constexpr Geometry corner{12, 0x73bcb61c, "discquarterwave00", "pCylinder3__lambert1"};
inline constexpr Geometry ring{13, 0x15ff15cd, "ripple03", "pCylinder1__lambert1"};
inline constexpr Geometry angle{14, 0x73bcb61d, "discquarterwave01", "pCylinder3__lambert1"};

struct Layer {
    uint32_t program;
    const Geometry* geometry;
    uint64_t secondary_texture = noise_texture;

    constexpr bool primary_palette() const { return program == 0x315 || program == 0x4ba; }
};

struct Effect {
    uint32_t ordinal;
    std::string_view name;
    std::array<Layer, 2> layers;

    constexpr uint32_t layer_count() const { return layers[1].program ? 2 : 1; }
};

inline constexpr Layer glow{0x315, nullptr};
// Park_Static emitter-set ordinals are contiguous for this family.
inline constexpr std::array effects{
    Effect{49, "Env_RiverRippleCorner", {{Layer{0x4ba, &corner}, glow}}},
    Effect{50, "Env_RiverRippleCornerLoop", {{Layer{0x4b9, &corner}, glow}}},
    Effect{51, "Env_RiverRippleCornerNight", {{Layer{0x4ba, &corner}, glow}}},
    Effect{52, "Env_RiverRippleDents", {{Layer{0x4b9, &corner}, {}}}},
    Effect{53, "Env_RiverRipplePoleLoop", {{Layer{0x5a2, &ring, pattern_texture}, glow}}},
    Effect{54, "Env_RiverRippleRightAngle", {{Layer{0x4bb, &angle}, {}}}},
};

inline const Effect* named(std::string_view name) {
    const auto found = std::ranges::find(effects, name, &Effect::name);
    return found == effects.end() ? nullptr : &*found;
}

inline bool supports(std::string_view name, uint32_t layer) {
    const auto* effect = named(name);
    return effect && layer < effect->layer_count();
}

}  // namespace native_scene::river_ripples
