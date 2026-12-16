#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace native_scene {

// std140 scene data for the opaque Park_UBER surface fragment.
struct alignas(16) ParkSurfaceScene {
    std::array<float, 4> camera_position{};
    std::array<float, 4> light_travel{};       // Env[23].xyz
    std::array<float, 4> light_rgb{};          // Env[5].rgb
    std::array<float, 4> hemisphere_top{};     // Env[1].rgb
    std::array<float, 4> hemisphere_bottom{};  // Env[2].rgb
    std::array<float, 4> drum_feature{};       // angle, offset, weight, Common[37].x
    std::array<float, 4> probe_controls{};     // gain, direct compensation, saturation, world-shadow mix
    std::array<float, 4> feature_targets{};    // Common[39]
    std::array<float, 4> surface_controls{};   // ground rejection, feature albedo, edge grazing, Common[20].x
    std::array<float, 4> edge_direction{};     // Common[10].xyz
    std::array<float, 4> edge_color{};         // Common[72].rgb
    std::array<float, 4> edge_view_axis{};     // Common[75].xyz
    std::array<float, 4> edge_curve{};         // Common[76]
    std::array<float, 4> tone{};               // Log exposure, saturation, enabled, unused
    std::array<float, 4> scatter_color{};      // RGB tint and Rayleigh weight
    std::array<float, 4> scatter_range{};      // Range, start distance, Mie weight, strength
    std::array<float, 4> ground_bounce{};       // Authored RGB irradiance and availability
};

struct alignas(16) ParkSurfaceGrazing {
    std::array<float, 4> first_color_exponent;  // Material[13].rgb and Material[18].x
    std::array<float, 4> second_color_gain;     // Material[14].rgb and Material[19].w

    bool operator==(const ParkSurfaceGrazing&) const = default;
};

// Vulkan guarantees a uniform buffer range of at least 16 KiB.
inline constexpr size_t park_surface_uniform_bytes = 16384;
inline constexpr size_t park_surface_grazing_capacity =
    (park_surface_uniform_bytes - sizeof(ParkSurfaceScene)) / sizeof(ParkSurfaceGrazing);

// The fragment range follows the vertex constants in the same pipeline layout.
inline constexpr uint32_t park_surface_material_offset = 112;
// Set in ParkSurfacePush::grazing_profile when the mix map keeps roughness in alpha (an RGBA BC7 mix).
// The low 31 bits stay the profile index; 0x7fffffff, like UINT32_MAX, selects no grazing profile.
inline constexpr uint32_t park_alpha_roughness_flag = 0x80000000u;
struct alignas(16) ParkSurfacePush {
    float dielectric_f0{};  // Material[7].w
    float feature{};        // Material[23].w
    uint32_t grazing_profile = UINT32_MAX;
    float probe_roughness_floor = -1.f;  // Material[19].z when the profile uses independent atlas roughness.
};

static_assert(sizeof(ParkSurfaceScene) == 272 && alignof(ParkSurfaceScene) == 16);
static_assert(sizeof(ParkSurfaceGrazing) == 32 && park_surface_grazing_capacity == 503);
static_assert(offsetof(ParkSurfaceScene, edge_curve) == 192);
static_assert(offsetof(ParkSurfaceScene, tone) == 208);
static_assert(offsetof(ParkSurfaceScene, scatter_range) == 240);
static_assert(offsetof(ParkSurfaceScene, ground_bounce) == 256);
static_assert(offsetof(ParkSurfacePush, feature) == 4 && offsetof(ParkSurfacePush, probe_roughness_floor) == 12);
static_assert(park_surface_material_offset + sizeof(ParkSurfacePush) == 128);

}  // namespace native_scene
