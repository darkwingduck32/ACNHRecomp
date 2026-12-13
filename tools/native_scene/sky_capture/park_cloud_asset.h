#pragma once

#include "park_clouds.h"
#include "../snapshot.h"

namespace native_scene {

struct ParkCloudVertex {
    std::array<float, 3> position;
    std::array<float, 2> uv0, uv1;
    float coverage;
};

struct ParkCloudGeometry {
    std::vector<ParkCloudVertex> vertices;
    std::vector<uint32_t> indices;
};

using ParkCloudWrapV = std::array<bool, park_cloud_texture_names.size()>;
inline constexpr uint8_t park_cloud_anisotropy = 4;
inline constexpr float park_cloud_max_lod = 13.f;

struct ParkCloudAsset {
    std::array<ParkCloudGeometry, park_cloud_names.size()> geometry;
    std::array<ParkCloudWrapV, park_cloud_names.size()> clamp_v{};
    std::array<Texture, park_cloud_texture_names.size()> textures;
    std::array<uint64_t, park_cloud_texture_names.size()> fingerprints;
    std::vector<Texture> weather_seeds;
    std::vector<uint64_t> weather_seed_fingerprints;
};

}  // namespace native_scene
