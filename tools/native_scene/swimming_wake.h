#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <string_view>

namespace native_scene::swimming_wake {

inline constexpr uint64_t wake_model = 0x5b4dff03;
inline constexpr uint32_t wake_model_index = 34;
inline constexpr uint64_t no_binding = UINT64_MAX;

inline constexpr uint64_t splash_intensity = 0x1be03f71;
inline constexpr uint64_t splash_normal = 0x779f136b;
inline constexpr uint64_t splash_sphere = 0x7b3bb8b5;
inline constexpr uint64_t ring_mesh = 0x643917f;
inline constexpr uint32_t ring_mesh_index = 39;
inline constexpr uint64_t ring_noise = 0x2041f8bc;
inline constexpr uint64_t ring_mask = 0x78582410;
inline constexpr uint64_t shore_ring_mask = 0x7d9a8421;

enum class Surface : uint8_t { ribbon, height_quad, droplet, sheet, foam, bubble, ring_mesh, ring_quad, shore_ring };

constexpr bool is_splash(Surface surface) {
    return surface == Surface::sheet || surface == Surface::foam;
}

constexpr bool is_depth_ring(Surface surface) {
    return surface == Surface::ring_mesh || surface == Surface::ring_quad || surface == Surface::shore_ring;
}

struct Layer {
    uint32_t emitter;
    uint32_t program;
    uint64_t texture;
    uint32_t sampling;
    Surface surface;
    uint8_t mode;
    bool keyed_palette{};
};

inline constexpr Layer dive_wake{1, 0x507, 0x2041f8bc, 0x0101, Surface::ribbon, 1};
inline constexpr Layer dive_burst{2, 0xf9, 0xd4c62ba3, 0, Surface::height_quad, 1};
inline constexpr Layer surface_wake{0, 0x508, 0x2041f8bc, 0x0101, Surface::ribbon, 1};
inline constexpr Layer stroke{0, 0x5a5, 0x2041f8bc, 0x0101, Surface::ribbon, 0};

constexpr Layer dive_droplet(uint32_t emitter, uint32_t program) {
    return {emitter, program, 0xb06714cf, 0x0202, Surface::droplet, 0};
}

constexpr Layer splash_sheet(uint32_t emitter, uint32_t program) {
    return {emitter, program, splash_sphere, 0x01000101, Surface::sheet, 1};
}

constexpr Layer surface_foam(uint32_t emitter) {
    return {emitter, 0x196, splash_intensity, 0x0201, Surface::foam, 1};
}

constexpr Layer depth_bubble(uint32_t emitter, uint32_t program, uint8_t mode = 1) {
    return {emitter, program, 0xb06714cf, 0x0101, Surface::bubble, mode, mode == 0};
}

constexpr Layer depth_ring(uint32_t emitter, uint32_t program) {
    return {emitter, program, ring_noise, 0x0101, Surface::ring_quad, 1};
}

inline constexpr Layer shore_ring{1, 0x50f, ring_noise, 0x0101, Surface::shore_ring, 1};

constexpr bool clips_at_water_surface(const Layer& layer) {
    return layer.program == 0x1d9 || layer.program == 0x1d8;
}

constexpr uint64_t model_binding(const Layer& layer) {
    if (layer.surface == Surface::ribbon || layer.surface == Surface::shore_ring) return wake_model;
    return layer.surface == Surface::ring_mesh ? ring_mesh : no_binding;
}

constexpr uint64_t detail_binding(const Layer& layer) {
    if (layer.surface == Surface::sheet) return splash_normal;
    if (layer.surface == Surface::shore_ring) return shore_ring_mask;
    return is_depth_ring(layer.surface) ? ring_mask : no_binding;
}

struct Effect {
    std::string_view name;
    uint32_t ordinal;
    std::array<Layer, 6> layers;
    uint32_t count = 1;
};

inline constexpr std::array effects{
    Effect{"Swm_DiveBubble", 1319, {depth_bubble(0, 0x324, 0)}},
    Effect{"Swm_DiveBubbleLimit", 1320, {Layer{0, 0x4b8, ring_noise, 0x0101, Surface::ring_mesh, 0, true}}},
    Effect{"Swm_DiveFishGetSmoke", 1321, {Layer{1, 0x420, ring_noise, 0x0101, Surface::ring_mesh, 1, true}}},
    Effect{"Swm_DiveInRipple", 1322, {dive_wake, dive_burst, dive_droplet(4, 0x32d), splash_sheet(6, 0x19f),
                                     depth_ring(0, 0x1bf), depth_ring(3, 0xf6)}, 6},
    Effect{"Swm_DiveJumpOutRipple", 1323, {Layer{0, 0x507, 0x2041f8bc, 0x0101, Surface::ribbon, 1},
                                          Layer{1, 0xf9, 0xd4c62ba3, 0, Surface::height_quad, 1},
                                          dive_droplet(3, 0x32d), splash_sheet(5, 0x19f), depth_ring(2, 0xf6)}, 5},
    Effect{"Swm_DiveOutRipple", 1324, {Layer{0, 0x507, 0x2041f8bc, 0x0101, Surface::ribbon, 1},
                                      Layer{1, 0xf9, 0xd4c62ba3, 0, Surface::height_quad, 1},
                                      dive_droplet(3, 0x32d), splash_sheet(5, 0x19f), depth_ring(2, 0xf6)}, 5},
    Effect{"Swm_DiveRipple", 1325, {Layer{0, 0xf7, 0xa2be061, 0, Surface::height_quad, 1}, dive_droplet(1, 0x32c)}, 2},
    Effect{"Swm_DiveRippleBubble", 1326, {depth_bubble(2, 0x1d1),
                                         Layer{1, 0x1ab, ring_noise, 0x0101, Surface::ring_quad, 1}}, 2},
    Effect{"Swm_DiveWaterColumn", 1327, {dive_droplet(3, 0x32c), splash_sheet(2, 0x1a0), depth_ring(0, 0x1bf)}, 3},
    Effect{"Swm_DiveWaterSplash", 1328, {splash_sheet(2, 0x1a0), depth_ring(0, 0x1c0)}, 2},
    Effect{"Swm_EmoteRipple", 1329, {surface_foam(0)}},
    Effect{"Swm_GetSplash", 1330, {stroke, surface_foam(1)}, 2},
    Effect{"Swm_InSeaRipple", 1331, {surface_wake, surface_foam(2), shore_ring}, 3},
    Effect{"Swm_KickBubble", 1332, {depth_bubble(0, 0x1d9)}},
    Effect{"Swm_KickBubbleSeo", 1333, {depth_bubble(0, 0x1d8)}},
    Effect{"Swm_OutSeaRipple", 1335, {surface_wake, surface_foam(2), shore_ring}, 3},
    Effect{"Swm_Ripple", 1336, {surface_foam(0)}},
    Effect{"Swm_StrideRippleHand", 1337, {Layer{0, 0xb3, 0x6c13304, 0, Surface::height_quad, 1}}},
    Effect{"Swm_SwimRipple", 1338, {stroke}},
    Effect{"Swm_WaitRipple", 1339, {Layer{0, 0x5a6, 0x2041f8bc, 0x0101, Surface::ribbon, 0}}},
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
