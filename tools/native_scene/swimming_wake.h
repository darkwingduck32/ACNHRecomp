#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <string_view>

namespace native_scene::swimming_wake {

inline constexpr uint64_t wake_model = 0x5b4dff03;
inline constexpr uint32_t wake_model_index = 34;
inline constexpr uint64_t no_binding = UINT64_MAX;

struct Layer {
    uint32_t emitter;
    uint32_t program;
    uint64_t texture;
    uint32_t sampling;
    bool model;
    uint8_t mode;
};

inline constexpr Layer dive_wake{1, 0x507, 0x2041f8bc, 0x0101, true, 1};
inline constexpr Layer dive_burst{2, 0xf9, 0xd4c62ba3, 0, false, 1};
inline constexpr Layer surface_wake{0, 0x508, 0x2041f8bc, 0x0101, true, 1};
inline constexpr Layer stroke{0, 0x5a5, 0x2041f8bc, 0x0101, true, 0};

struct Effect {
    std::string_view name;
    uint32_t ordinal;
    std::array<Layer, 2> layers;
    uint32_t count = 1;
};

inline constexpr std::array effects{
    Effect{"Swm_DiveInRipple", 1322, {dive_wake, dive_burst}, 2},
    Effect{"Swm_DiveJumpOutRipple", 1323, {Layer{0, 0x507, 0x2041f8bc, 0x0101, true, 1},
                                          Layer{1, 0xf9, 0xd4c62ba3, 0, false, 1}}, 2},
    Effect{"Swm_DiveOutRipple", 1324, {Layer{0, 0x507, 0x2041f8bc, 0x0101, true, 1},
                                      Layer{1, 0xf9, 0xd4c62ba3, 0, false, 1}}, 2},
    Effect{"Swm_DiveRipple", 1325, {Layer{0, 0xf7, 0xa2be061, 0, false, 1}}},
    Effect{"Swm_GetSplash", 1330, {stroke}},
    Effect{"Swm_InSeaRipple", 1331, {surface_wake}},
    Effect{"Swm_OutSeaRipple", 1335, {surface_wake}},
    Effect{"Swm_StrideRippleHand", 1337, {Layer{0, 0xb3, 0x6c13304, 0, false, 1}}},
    Effect{"Swm_SwimRipple", 1338, {stroke}},
    Effect{"Swm_WaitRipple", 1339, {Layer{0, 0x5a6, 0x2041f8bc, 0x0101, true, 0}}},
};

inline const Effect* named(std::string_view name) {
    const auto it = std::ranges::find(effects, name, &Effect::name);
    return it == effects.end() ? nullptr : &*it;
}

inline bool supports(std::string_view name, uint32_t layer) {
    const auto* effect = named(name);
    return effect && layer < effect->count;
}

}  // namespace native_scene::swimming_wake
