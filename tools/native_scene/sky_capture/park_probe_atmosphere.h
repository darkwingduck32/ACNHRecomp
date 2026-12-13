#pragma once

#include "park_probe_sky.h"
#include "park_sky_atmosphere.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace native_scene {

inline constexpr uint32_t park_probe_face_count = 6;

struct alignas(16) ParkProbeAtmosphereDraw {
    using Row = std::array<float, 4>;

    ParkSkyAtmosphere sky;
    Row eye_gain;
    Row scatter_origin_radius;
    std::array<Row, 3> axes;  // Right, down, forward for a positive-height Vulkan viewport.
};
static_assert(sizeof(ParkProbeAtmosphereDraw) == 224 &&
              offsetof(ParkProbeAtmosphereDraw, eye_gain) == 144 &&
              offsetof(ParkProbeAtmosphereDraw, scatter_origin_radius) == 160 &&
              offsetof(ParkProbeAtmosphereDraw, axes) == 176);

struct ParkProbeAtmosphereFace {
    std::array<ParkProbeAtmosphereDraw::Row, 4> clip_from_world;
    ParkProbeAtmosphereDraw draw;
};

inline std::optional<std::array<ParkProbeAtmosphereDraw::Row, 4>> make_park_probe_projection(
    uint32_t layer, const std::array<float, 3>& eye, float near_plane, float far_plane) {
    using Axis = std::array<float, 3>;
    using Row = ParkProbeAtmosphereDraw::Row;

    // The cube layers follow Vulkan order, with world Z reversed by the game.
    constexpr std::array<Axis, park_probe_face_count> right{{
        {0, 0, 1}, {0, 0, -1}, {1, 0, 0}, {1, 0, 0}, {1, 0, 0}, {-1, 0, 0}}};
    constexpr std::array<Axis, park_probe_face_count> down{{
        {0, -1, 0}, {0, -1, 0}, {0, 0, -1}, {0, 0, 1}, {0, -1, 0}, {0, -1, 0}}};
    constexpr std::array<Axis, park_probe_face_count> forward{{
        {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, -1}, {0, 0, 1}}};

    const auto& [eye_x, eye_y, eye_z] = eye;
    if (layer >= park_probe_face_count || !std::isfinite(eye_x) || !std::isfinite(eye_y) || !std::isfinite(eye_z) ||
        !std::isfinite(far_plane) || !(near_plane > 0.f && far_plane > near_plane))
        return std::nullopt;

    const float depth = far_plane / (far_plane - near_plane);
    const auto make_row = [&](const Axis& axis) -> Row {
        return {axis[0], axis[1], axis[2], -(axis[0] * eye_x + axis[1] * eye_y + axis[2] * eye_z)};
    };
    const Row x = make_row(right[layer]);
    const Row y = make_row(down[layer]);
    const Row w = make_row(forward[layer]);
    const Row z{depth * w[0], depth * w[1], depth * w[2], depth * (w[3] - near_plane)};
    if (!std::isfinite(z[3])) return std::nullopt;
    return std::array{x, y, z, w};
}

// Uses the evaluated inputs for this face's source frame. The caller supplies
// the native SkyScatter lookup and draws any CloudVR, Moon and proxy geometry.
inline std::optional<ParkProbeAtmosphereFace> make_park_probe_atmosphere_face(
    uint32_t layer, const std::optional<ParkSkyAtmosphere>& sky, const std::optional<ParkProbeSkyState>& probe) {
    if (!sky || !probe || !valid_park_sky_atmosphere(*sky) || !valid_park_probe_sky(*probe) ||
        sky->transition[0] != 0.f || sky->lookup[2] != 0.f || probe->sky_scatter_gain < 0.f)
        return std::nullopt;
    const auto projection = make_park_probe_projection(layer, probe->eye, 1.f, 10000.f);
    if (!projection) return std::nullopt;

    constexpr float radius = 2000.f;  // Unscaled ParkVR probe dome from the original archive.
    const auto& [eye_x, eye_y, eye_z] = probe->eye;
    const auto& [origin_x, origin_y, origin_z] = probe->scatter_origin;
    const auto direction = [](const auto& row) { return std::array{row[0], row[1], row[2], 0.f}; };
    return ParkProbeAtmosphereFace{*projection,
        {*sky, {eye_x, eye_y, eye_z, probe->sky_scatter_gain}, {origin_x, origin_y, origin_z, radius},
         {direction((*projection)[0]), direction((*projection)[1]), direction((*projection)[3])}}};
}

}  // namespace native_scene
