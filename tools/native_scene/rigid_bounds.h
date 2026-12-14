#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <optional>
#include <span>

namespace native_scene::rigid_bounds {

struct Bounds {
    std::array<float, 3> lo, hi;
};

inline void extend_bounds(Bounds& bounds, const std::array<float, 3>& position) {
    for (std::size_t axis = 0; axis < position.size(); ++axis) {
        bounds.lo[axis] = std::min(bounds.lo[axis], position[axis]);
        bounds.hi[axis] = std::max(bounds.hi[axis], position[axis]);
    }
}

inline std::optional<Bounds> local_bounds(std::span<const std::array<float, 3>> positions) {
    if (positions.empty()) return std::nullopt;
    Bounds bounds{positions.front(), positions.front()};
    for (const auto& position : positions) extend_bounds(bounds, position);
    return bounds;
}

struct WorldBounds {
    std::array<double, 3> lo, hi, magnitude;
    bool bounded;
};

struct ClipPlane {
    std::array<double, 4> coefficient, error_weight;
};

struct Interval {
    double lo, hi;
};

inline constexpr double bounds_magnitude_limit = 1e8;

struct DeformationBounds {
    double frequency_x, displacement_x, frequency_z, displacement_z;
    double angle, offset, intensity, radius, abs_radius;
    bool valid;
};

inline bool deformation_affects_bounds(std::span<const float, 4> wave, std::span<const float, 4> drum) {
    return wave[1] != 0.0f || wave[3] != 0.0f || drum[2] != 0.0f;
}

inline DeformationBounds prepare_deformation_bounds(std::span<const float, 4> wave,
                                                    std::span<const float, 4> drum) {
    constexpr double radians_per_unit = std::numbers::pi / (180.0 * 160.0);
    const double radius = drum[2] == 0.0f ? 0.0 : double(drum[3]) / drum[0];
    const double abs_radius = std::abs(radius);
    return {std::abs(wave[0]), 0.5 * std::abs(wave[1]), std::abs(wave[2]), 0.5 * std::abs(wave[3]),
            drum[0] * radians_per_unit, drum[1], drum[2], radius, abs_radius,
            abs_radius <= bounds_magnitude_limit && std::abs(drum[2]) <= 16.0f};
}

inline Interval scaled(Interval range, double scale) {
    const double first = range.lo * scale, second = range.hi * scale;
    return {std::min(first, second), std::max(first, second)};
}

inline Interval product(Interval a, Interval b) {
    const auto [lo, hi] = std::minmax({a.lo * b.lo, a.lo * b.hi, a.hi * b.lo, a.hi * b.hi});
    return {lo, hi};
}

inline double magnitude(Interval range) { return std::max(std::abs(range.lo), std::abs(range.hi)); }

inline Interval sum(Interval a, Interval b) { return {a.lo + b.lo, a.hi + b.hi}; }

inline Interval sine_range(Interval angle) {
    constexpr double half_pi = std::numbers::pi / 2;
    constexpr double period = 2 * std::numbers::pi;
    const auto contains_extremum = [&](double phase) {
        return std::ceil((angle.lo - phase) / period) <= std::floor((angle.hi - phase) / period);
    };
    auto [lo, hi] = std::minmax({std::sin(angle.lo), std::sin(angle.hi)});
    if (contains_extremum(-half_pi)) lo = -1.0;
    if (contains_extremum(half_pi)) hi = 1.0;
    return {lo, hi};
}

inline bool bound_deformation(std::array<double, 3>& lo, std::array<double, 3>& hi,
                              std::array<double, 3>& world_magnitude, const DeformationBounds& parameters) {
    // Keep extreme transforms and wave arguments on the GPU. The bounded path uses
    // monotonic trigonometric ranges and leaves room for shader float arithmetic.
    if (!parameters.valid || std::ranges::max(world_magnitude) > bounds_magnitude_limit ||
        (parameters.displacement_x && world_magnitude[2] * parameters.frequency_z > bounds_magnitude_limit) ||
        (parameters.displacement_z && world_magnitude[0] * parameters.frequency_x > bounds_magnitude_limit))
        return false;

    const auto extend = [&](std::size_t axis, double displacement) -> Interval {
        const double margin = displacement * 1.00001 + world_magnitude[axis] * 1e-6 + 1e-6;
        return {lo[axis] - margin, hi[axis] + margin};
    };
    const Interval x = extend(0, parameters.displacement_x);
    Interval y = extend(1, 0.0);
    Interval z = extend(2, parameters.displacement_z);
    if (parameters.intensity != 0.0) {
        auto t = scaled(sum(z, {parameters.offset, parameters.offset}), parameters.angle);
        constexpr double trig_margin = 2e-6;
        t = sum(t, {-trig_margin, trig_margin});
        const double farthest = magnitude(t);
        if (farthest > bounds_magnitude_limit) return false;
        Interval cos_minus_one, sine;
        if (farthest < std::numbers::pi / 2) {
            const double closest = std::clamp(0.0, t.lo, t.hi);
            const double far_square = farthest * farthest, near_square = closest * closest;
            // The alternating Taylor series bound both functions on this monotonic interval.
            cos_minus_one = {-0.5 * far_square - trig_margin,
                             near_square * (-0.5 + near_square / 24.0) + trig_margin};
            const auto cubic_sine = [](double angle) { return angle * (1.0 - angle * angle / 6.0); };
            const double sine_margin = far_square * far_square * farthest / 120.0 + trig_margin;
            sine = {cubic_sine(t.lo) - sine_margin, cubic_sine(t.hi) + sine_margin};
        } else {
            // Keep casters on the far side of the drum. The padded angle also
            // covers float error in the offset, multiplication and conversion.
            const double argument_error = 1e-5 * (magnitude(z) + std::abs(parameters.offset)) *
                                          std::abs(parameters.angle);
            t = sum(t, {-argument_error, argument_error});
            sine = sum(sine_range(t), {-trig_margin, trig_margin});
            const double half_pi = std::numbers::pi / 2;
            cos_minus_one = sum(sine_range(sum(t, {half_pi, half_pi})),
                                {-1.0 - trig_margin, -1.0 + trig_margin});
        }
        const Interval height = sum(y, {parameters.radius, parameters.radius});
        // These are the interval forms of the vertex shader's interpolation.
        y = sum(y, scaled(product(height, cos_minus_one), parameters.intensity));
        z = sum(scaled(z, 1.0 - parameters.intensity), scaled(product(height, sine), parameters.intensity));
        const double margin = 1e-5 * (parameters.abs_radius + magnitude(y) + magnitude(z) +
                                      world_magnitude[1] + world_magnitude[2]) + 1e-6;
        y = sum(y, {-margin, margin});
        z = sum(z, {-margin, margin});
    }
    lo = {x.lo, y.lo, z.lo};
    hi = {x.hi, y.hi, z.hi};
    world_magnitude = {magnitude(x), magnitude(y), magnitude(z)};
    return true;
}

inline std::array<ClipPlane, 6> clip_planes(std::span<const float, 16> camera) {
    std::array<ClipPlane, 6> planes{};
    for (std::size_t axis = 0; axis < 3; ++axis) {
        const bool zero_to_one = axis == 2;
        for (std::size_t col = 0; col < 4; ++col) {
            const double coordinate = camera[axis * 4 + col];
            const double w = camera[12 + col];
            const double near_origin = zero_to_one ? 0.0 : w;
            planes[axis * 2].coefficient[col] = near_origin + coordinate;
            planes[axis * 2].error_weight[col] = std::abs(near_origin) + std::abs(coordinate);
            planes[axis * 2 + 1].coefficient[col] = w - coordinate;
            planes[axis * 2 + 1].error_weight[col] = std::abs(w) + std::abs(coordinate);
        }
    }
    return planes;
}

inline WorldBounds affine_bounds(const Bounds& bounds, std::span<const float, 12> m) {
    WorldBounds world{};
    if (m[1] == 0 && m[2] == 0 && m[4] == 0 && m[6] == 0 && m[8] == 0 && m[9] == 0) {
        for (std::size_t axis = 0; axis < 3; ++axis) {
            const double scale = m[axis * 5];
            const double translation = m[axis * 4 + 3];
            const auto [lo, hi] = scaled({bounds.lo[axis], bounds.hi[axis]}, scale);
            world.lo[axis] = translation + lo;
            world.hi[axis] = translation + hi;
            world.magnitude[axis] = std::abs(translation) + std::max(std::abs(lo), std::abs(hi));
        }
        world.bounded = true;
        return world;
    }
    for (std::size_t axis = 0; axis < 3; ++axis) {
        const double translation = m[axis * 4 + 3];
        world.lo[axis] = world.hi[axis] = translation;
        world.magnitude[axis] = std::abs(translation);
        for (std::size_t col = 0; col < 3; ++col) {
            const double scale = m[axis * 4 + col];
            const double lo = scale * bounds.lo[col];
            const double hi = scale * bounds.hi[col];
            world.lo[axis] += std::min(lo, hi);
            world.hi[axis] += std::max(lo, hi);
            world.magnitude[axis] += std::max(std::abs(lo), std::abs(hi));
        }
    }
    world.bounded = true;
    return world;
}

inline bool intersects_frustum(const WorldBounds& world, std::span<const ClipPlane, 6> planes) {
    if (!world.bounded) return true;
    for (const auto& plane : planes) {
        const auto& p = plane.coefficient;
        double maximum = p[3];
        for (std::size_t axis = 0; axis < 3; ++axis)
            maximum += p[axis] * (p[axis] > 0 ? world.hi[axis] : world.lo[axis]);
        // Leave uncertain edges to GPU clipping, including cancellation in w - z.
        const auto& w = plane.error_weight;
        const double scale = w[3] + w[0] * world.magnitude[0] + w[1] * world.magnitude[1] + w[2] * world.magnitude[2];
        if (maximum < -(1e-5 * scale + 1e-6))
            return false;
    }
    return true;
}

// The caller can prepare the clip planes and active deformation once per frame.
inline std::optional<bool> intersects_rigid_bounds(const Bounds& bounds, std::span<const float, 12> model,
                                                  std::span<const ClipPlane, 6> planes,
                                                  const DeformationBounds* deformation = nullptr) {
    auto world = affine_bounds(bounds, model);
    if (deformation && !bound_deformation(world.lo, world.hi, world.magnitude, *deformation))
        return std::nullopt;
    return intersects_frustum(world, planes);
}

}  // namespace native_scene::rigid_bounds
