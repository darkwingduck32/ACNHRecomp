#pragma once

#include "../snapshot.h"

namespace native_scene {

struct ProbeTerrainMaterial {
    float dielectric_f0, metalness, ambient;
};

struct ProbeCliffAsset {
    Mesh mesh;
    Texture albedo, normal, mix;
    ProbeTerrainMaterial material;
};

struct ProbeGrassAsset {
    Mesh mesh;
    Texture normal, mix, gradation, edge_gradation;
    ProbeTerrainMaterial material;
    // Scale U/V and bias U/V after the evaluated grass projection.
    std::array<std::array<float, 4>, 2> uv_transform;
    float edge_exponent, normal_bias;
};

// The source sections are rigid, opaque, CCW front-only and use LEQUAL depth writes.
struct ProbeTerrainAsset {
    ProbeCliffAsset cliff;
    ProbeGrassAsset grass;
};

}  // namespace native_scene
