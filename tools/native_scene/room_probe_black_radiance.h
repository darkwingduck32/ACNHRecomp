#pragma once

#include "room_probe_visibility.h"

#include <limits>
#include <numbers>
#include <string_view>

namespace native_scene {

inline constexpr RoomProbePoint greenhouse_black_probe_eye{236.f, 20.f, 244.8f};
inline constexpr RoomProbeTransform greenhouse_black_vr_transform{
    .3f, 0.f, 0.f, 262.f, 0.f, .3f, 0.f, 18.f, 0.f, 0.f, .3f, 288.f};
inline constexpr RoomProbeTransform greenhouse_rigid_writer_transform{
    1.f, 0.f, 0.f, 160.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 160.f};

struct RoomProbeBlackHull {
    RoomProbePoint eye;
    double minimum_plane_distance, maximum_vertex_distance;
};

// The original closed inward-wound hull, black material and stock six-face
// placement were verified from its ROMFS geometry and runtime material data.
// The caller supplies the transform and material proof from the evaluated actor.
inline std::optional<RoomProbeBlackHull> greenhouse_black_probe_hull(
    std::string_view room, const RoomProbePoint& eye, const RoomProbeTransform& world_from_black_vr,
    bool evaluated_opaque_black_material) {
    if (!evaluated_opaque_black_material || room != "IdrMuseumInsect_0" ||
        eye != greenhouse_black_probe_eye || world_from_black_vr != greenhouse_black_vr_transform) return {};
    // These bounds round outwards from 519.520239577 and 710.422295587.
    return RoomProbeBlackHull{eye, 519.520, 710.423};
}

// The maximum Euclidean distance from the face eye over all original positions
// in the given local bounds and their conservative world-space displacement.
// The caller supplies all deformation, including skinning and wind if enabled.
inline std::optional<double> black_probe_writer_radius(
    const RoomProbeBounds& local, const RoomProbeTransform& world_from_local,
    const RoomProbePoint& eye, const RoomProbePoint& world_displacement_extent) {
    if (!valid_probe_bounds(local) || !finite_probe_coordinates(world_from_local) || !finite_probe_coordinates(eye) ||
        !finite_probe_coordinates(world_displacement_extent) ||
        std::ranges::any_of(world_displacement_extent, [](float value) { return value < 0.f; })) return {};
    double farthest_squared = 0.;
    for (unsigned corner = 0; corner < 8; ++corner) {
        std::array<double, 3> point{};
        for (unsigned i = 0; i < point.size(); ++i)
            point[i] = double(local.center[i]) + ((corner & (1u << i)) ? local.extent[i] : -local.extent[i]);
        double distance_squared = 0.;
        for (unsigned i = 0; i < point.size(); ++i) {
            const float* row = world_from_local.data() + i * 4;
            const double offset = point[0] * row[0] + point[1] * row[1] + point[2] * row[2] + double(row[3]) - eye[i];
            const double extent = std::abs(offset) + world_displacement_extent[i];
            distance_squared += extent * extent;
        }
        farthest_squared = std::max(farthest_squared, distance_squared);
    }
    const double radius = std::sqrt(farthest_squared);
    return std::isfinite(radius) ? std::optional{radius} : std::nullopt;
}

struct RoomProbeGeometryRadius {
    uint32_t first_index, index_count;
    RoomProbeBounds bounds;
    double fixed_radius;
};

// Keep per-submesh bounds from the decoded indexed vertices. A merged authored box can
// enclose distant empty corners, especially for the separated window quads.
inline std::vector<RoomProbeGeometryRadius> greenhouse_geometry_radii(
    std::span<const uint32_t> indices, const RoomProbeSubmeshes& submeshes, const auto& position) {
    std::vector<RoomProbeGeometryRadius> radii;
    const auto measure = [&](uint32_t first, uint32_t count) {
        auto lower = position(indices[first]);
        auto upper = lower;
        double squared_radius = 0;
        for (const auto index : indices.subspan(first, count)) {
            const auto point = position(index);
            double squared = 0;
            for (size_t i = 0; i < point.size(); ++i) {
                lower[i] = std::min(lower[i], point[i]);
                upper[i] = std::max(upper[i], point[i]);
                const double delta = double(point[i]) + greenhouse_rigid_writer_transform[4 * i + 3] - greenhouse_black_probe_eye[i];
                squared += delta * delta;
            }
            squared_radius = std::max(squared_radius, squared);
        }
        RoomProbeBounds bounds;
        for (size_t i = 0; i < lower.size(); ++i) {
            bounds.center[i] = static_cast<float>((double(lower[i]) + upper[i]) * .5);
            bounds.extent[i] = std::nextafter(std::max(upper[i] - bounds.center[i], bounds.center[i] - lower[i]),
                                             std::numeric_limits<float>::infinity());
        }
        radii.push_back({first, count, bounds, std::sqrt(squared_radius)});
    };
    if (submeshes.submeshes.empty()) measure(0, submeshes.index_count);
    else for (const auto& part : submeshes.submeshes) measure(part.first_index, part.index_count);
    return radii;
}

inline std::optional<std::array<double, 2>> greenhouse_black_probe_depth(
    const RoomProbeClip& clip, const RoomProbePoint& eye, size_t face) {
    // The six original 90-degree views have exact signed-world-axis bases.
    constexpr std::array<std::array<RoomProbePoint, 3>, 6> bases{{
        {{{0, 0, 1}, {0, -1, 0}, {1, 0, 0}}}, {{{0, 0, -1}, {0, -1, 0}, {-1, 0, 0}}},
        {{{1, 0, 0}, {0, 0, -1}, {0, 1, 0}}}, {{{1, 0, 0}, {0, 0, 1}, {0, -1, 0}}},
        {{{1, 0, 0}, {0, -1, 0}, {0, 0, -1}}}, {{{-1, 0, 0}, {0, -1, 0}, {0, 0, 1}}},
    }};
    if (face >= bases.size()) return {};
    const auto& basis = bases[face];
    constexpr std::array<size_t, 3> rows{0, 1, 3};
    for (size_t i = 0; i < rows.size(); ++i) {
        const auto& row = clip[rows[i]];
        const auto& axis = basis[i];
        if (!std::ranges::equal(std::span(row).first<3>(), axis) ||
            row[3] != -(axis[0] * eye[0] + axis[1] * eye[1] + axis[2] * eye[2])) return {};
    }
    double scale = 0;
    for (size_t i = 0; i < 3; ++i) scale += double(clip[2][i]) * basis[2][i];
    if (!std::isfinite(scale) || scale <= 1.) return {};
    for (size_t i = 0; i < 3; ++i)
        if (clip[2][i] != scale * basis[2][i]) return {};
    const double near_plane = clip[3][3] - clip[2][3] / scale;
    if (!std::isfinite(near_plane) || near_plane <= 0.) return {};
    return std::array{near_plane, near_plane * scale / (scale - 1.)};
}

enum class RoomProbeBlackWriterOrder {
    unknown,
    // Prior colored fragments write the same camera depth, without custom depth.
    prior_depth_write,
    // Subsequent RGB uses src*srcAlpha + dst*(1-srcAlpha), leaving depth unchanged.
    later_source_alpha,
};

struct RoomProbeBlackWriterBound {
    RoomProbeBlackWriterOrder order{};
    double maximum_radius{};
    bool no_active_attachment_reads{};
    bool rgb_independent_of_destination_alpha{};
};

struct RoomProbeBlackRadianceFace {
    RoomProbePoint eye{};
    double near_plane{}, far_plane{};
    // Positive-Z camera depth, a 90-degree square face and D16 precision or better.
    bool verified_depth_perspective{};
    bool all_writers_accounted{};
    bool projection_reads_only_rgb{};
    bool seed_rgb_is_zero{};
};

// Inclusion or omission of the opaque black shell then produces identical
// filtered RGB with the zero-RGB seed. Coverage is a caller-owned scene fact.
inline bool room_probe_black_seed_matches_radiance(
    const RoomProbeBlackRadianceFace& face, const RoomProbeBlackHull& hull,
    std::span<const RoomProbeBlackWriterBound> writers) {
    if (!face.verified_depth_perspective || !face.all_writers_accounted || !face.projection_reads_only_rgb ||
        !face.seed_rgb_is_zero || !finite_probe_coordinates(face.eye) || face.eye != hull.eye ||
        !std::isfinite(face.near_plane) || !std::isfinite(face.far_plane) ||
        !std::isfinite(hull.minimum_plane_distance) || !std::isfinite(hull.maximum_vertex_distance) ||
        face.near_plane <= 0. || face.far_plane <= face.near_plane ||
        hull.minimum_plane_distance <= 0. || hull.maximum_vertex_distance < hull.minimum_plane_distance) return false;

    // Outward tolerance from the conservative stock depth-separation calculation.
    constexpr double world_margin = .01;
    const double nearest_shell = hull.minimum_plane_distance - world_margin;
    if (face.near_plane >= nearest_shell / std::numbers::sqrt3 ||
        face.far_plane <= hull.maximum_vertex_distance + world_margin) return false;

    double farthest_prior = 0.;
    bool later = false;
    for (const auto& writer : writers) {
        if (!writer.no_active_attachment_reads || !writer.rgb_independent_of_destination_alpha) return false;
        if (writer.order == RoomProbeBlackWriterOrder::later_source_alpha) {
            later = true;
        } else {
            if (writer.order != RoomProbeBlackWriterOrder::prior_depth_write || later ||
                !std::isfinite(writer.maximum_radius) || writer.maximum_radius < 0.) return false;
            farthest_prior = std::max(farthest_prior, writer.maximum_radius);
        }
    }

    // Along any covered ray, camera-axis depth grows with radius. The smallest
    // normalized separation occurs on the face-normal ray. Leave more than one
    // D16 step for rounding on both sides of the comparison.
    const double farthest = std::max(face.near_plane, farthest_prior + world_margin);
    const double depth_scale = face.near_plane * face.far_plane / (face.far_plane - face.near_plane);
    const double steps = (1. / farthest - 1. / nearest_shell) * depth_scale * 65535.;
    return std::isfinite(steps) && steps > 2.;
}

} // namespace native_scene
