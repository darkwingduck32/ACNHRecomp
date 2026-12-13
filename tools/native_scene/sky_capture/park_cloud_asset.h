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

struct ParkCloudAsset {
    std::array<ParkCloudGeometry, park_cloud_names.size()> geometry;
    std::array<Texture, park_cloud_texture_names.size()> textures;
    std::array<uint64_t, park_cloud_texture_names.size()> fingerprints;
};

}  // namespace native_scene
