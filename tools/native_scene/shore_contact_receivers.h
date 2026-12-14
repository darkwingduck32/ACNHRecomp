#pragma once

#include "snapshot.h"

#include <stop_token>
#include <unordered_map>

namespace native_scene {

class ShoreContactReceivers {
public:
    struct Surface {
        float height;
        bool water;
    };

    explicit ShoreContactReceivers(const Scene& shoreline, std::stop_token stop = {}) {
        for (const auto& instance : shoreline.instances) {
            if (stop.stop_requested()) return;
            const auto& mesh = shoreline.meshes.at(instance.mesh);
            const bool water = ocean_surface(mesh.water);
            if ((!water && mesh.water != WaterSurface::none) || mesh.seabed || mesh.shoreline_foam) continue;
            const auto point = [&](uint32_t index) {
                const auto& position = mesh.positions.at(index);
                const auto& model = instance.model;
                return Point{model[0] * position[0] + model[1] * position[1] + model[2] * position[2] + model[3],
                             model[4] * position[0] + model[5] * position[1] + model[6] * position[2] + model[7],
                             model[8] * position[0] + model[9] * position[1] + model[10] * position[2] + model[11]};
            };
            for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3)
                insert(point(mesh.indices[i]), point(mesh.indices[i + 1]), point(mesh.indices[i + 2]), water);
        }
    }

    std::optional<Surface> at(float x, float z, bool water_only) const {
        if (!valid_coordinate(x) || !valid_coordinate(z)) return {};
        const auto bucket = cells_.find(key(cell(x), cell(z)));
        if (bucket == cells_.end()) return {};
        std::optional<Surface> highest;
        for (const auto index : bucket->second) {
            const auto& triangle = triangles_[index];
            const float dx = x - triangle.origin[0], dz = z - triangle.origin[2];
            const float u = (dx * triangle.second[2] - dz * triangle.second[0]) * triangle.inverse_area;
            const float v = (dz * triangle.first[0] - dx * triangle.first[2]) * triangle.inverse_area;
            constexpr float edge_epsilon = 1e-5f;
            if (u < -edge_epsilon || v < -edge_epsilon || u + v > 1.f + edge_epsilon) continue;
            const float height = triangle.origin[1] + u * triangle.first[1] + v * triangle.second[1];
            if (!highest || height > highest->height || (height == highest->height && triangle.water))
                highest = Surface{height, triangle.water};
        }
        if (highest && water_only && !highest->water) return {};
        return highest;
    }

private:
    using Point = std::array<float, 3>;
    struct Triangle {
        Point origin, first, second;
        float inverse_area;
        bool water;
    };

    static bool valid_coordinate(float value) { return std::isfinite(value) && std::abs(value) < 10000.f; }
    static int cell(float coordinate) { return static_cast<int>(std::floor(coordinate / 20.f)); }
    static uint64_t key(int x, int z) { return (uint64_t(static_cast<uint32_t>(x)) << 32) | static_cast<uint32_t>(z); }

    void insert(const Point& a, const Point& b, const Point& c, bool water) {
        for (const auto& point : {a, b, c})
            if (!std::ranges::all_of(point, valid_coordinate)) return;
        const Point first{b[0] - a[0], b[1] - a[1], b[2] - a[2]};
        const Point second{c[0] - a[0], c[1] - a[1], c[2] - a[2]};
        const float area = first[0] * second[2] - first[2] * second[0];
        if (std::abs(area) <= 1e-5f) return;
        const auto index = static_cast<uint32_t>(triangles_.size());
        triangles_.push_back({a, first, second, 1.f / area, water});
        const int min_x = cell(std::min({a[0], b[0], c[0]})), max_x = cell(std::max({a[0], b[0], c[0]}));
        const int min_z = cell(std::min({a[2], b[2], c[2]})), max_z = cell(std::max({a[2], b[2], c[2]}));
        for (int x = min_x; x <= max_x; ++x)
            for (int z = min_z; z <= max_z; ++z)
                cells_[key(x, z)].push_back(index);
    }

    std::vector<Triangle> triangles_;
    std::unordered_map<uint64_t, std::vector<uint32_t>> cells_;
};

}  // namespace native_scene
