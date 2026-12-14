#pragma once

#include "frame_stream.h"
#include "game_asset.h"

#include <cmath>

namespace native_scene::fishing_line {

using Point = std::array<float, 3>;

struct Anchor {
    uint32_t item{};
    Point position{};
    bool ambiguous{};

    void observe(uint32_t id, Point point) {
        ambiguous |= item != 0;
        item = id;
        position = point;
    }
};

inline Point skinned_point(const GameSkinnedPoint& point, std::span<const NativeSceneLiveBone> palette) {
    Point result{};
    for (size_t slot = 0; slot < point.skin.weights.size(); ++slot) {
        if (!point.skin.weights[slot]) continue;
        const auto& transform = palette[point.skin.joints[slot]].model;
        const float weight = point.skin.weights[slot] / 255.f;
        for (size_t axis = 0; axis < 3; ++axis) {
            const auto row = transform + 4 * axis;
            result[axis] += weight * (row[0] * point.position[0] + row[1] * point.position[1] +
                                      row[2] * point.position[2] + row[3]);
        }
    }
    return result;
}

inline Scene ribbon() {
    // The alpha profile softens subpixel coverage without a separate line rasterizer.
    Scene scene{};
    scene.textures.push_back(Texture{1, 3, {255, 255, 255, 0, 255, 255, 255, 255, 255, 255, 255, 0}});
    scene.meshes.push_back(Mesh{
        .positions = {{0, -0.5f, 0}, {0, 0.5f, 0}, {1, -0.5f, 0}, {1, 0.5f, 0}},
        .indices = {0, 2, 1, 1, 2, 3},
        .texcoords = {{0.5f, 0}, {0.5f, 1}, {0.5f, 0}, {0.5f, 1}},
        .texture = 0,
        .alpha_blend = true,
        .soft_depth = SoftDepthMaterial{.unlit_pigment = true},
        .casts_directional_shadow = false,
    });
    return scene;
}

inline Point cross(Point a, Point b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

inline std::optional<NativeSceneLiveInstance> placement(uint32_t mesh, const Anchor& rod, const Anchor& bobber,
                                                        const std::array<float, 16>& view_projection) {
    if (!rod.item || rod.item != bobber.item || rod.ambiguous || bobber.ambiguous) return std::nullopt;
    const auto& start = rod.position;
    const auto& end = bobber.position;
    const Point direction{end[0] - start[0], end[1] - start[1], end[2] - start[2]};
    const auto view = cross({view_projection[0], view_projection[1], view_projection[2]},
                            {view_projection[4], view_projection[5], view_projection[6]});
    const auto side = cross(direction, view);
    const auto length = std::hypot(side[0], side[1], side[2]);
    if (!std::isfinite(length) || length <= 1e-8f) return std::nullopt;
    constexpr float width = 0.42f;
    NativeSceneLiveInstance line{mesh, {0.88f, 0.92f, 0.94f, 0.66f}, {}};
    for (size_t axis = 0; axis < 3; ++axis) {
        line.model[4 * axis] = direction[axis];
        line.model[4 * axis + 1] = width * side[axis] / length;
        line.model[4 * axis + 2] = view[axis];
        line.model[4 * axis + 3] = start[axis];
    }
    return line;
}

}  // namespace native_scene::fishing_line
