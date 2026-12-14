#pragma once

#include "../snapshot.h"

#include <string>

namespace native_scene {

enum class RoomProbeOpaqueProfile : uint8_t {
    room_surface, room_detail, wall_surface, cutout_foliage, wood_fence, window_emission, grass, soil_road, cliff_fringe,
    proc_grass, grass_xlu
};

inline constexpr bool room_probe_ground_lighting(RoomProbeOpaqueProfile profile) {
    return profile == RoomProbeOpaqueProfile::grass || profile == RoomProbeOpaqueProfile::soil_road ||
        profile == RoomProbeOpaqueProfile::cliff_fringe || profile == RoomProbeOpaqueProfile::grass_xlu;
}

inline constexpr bool room_probe_straight_alpha(RoomProbeOpaqueProfile profile) {
    return profile == RoomProbeOpaqueProfile::cliff_fringe || profile == RoomProbeOpaqueProfile::grass_xlu;
}
enum class RoomProbeCubeCull : uint8_t { back, none };

struct RoomProbeOpaqueMaterial {
    RoomProbeOpaqueProfile profile;
    float inside_ao_multiply_intensity;
    float fresnel_offset;
    float metalness;
    float force_alpha;
    float ibl_albedo_brightness;
    float game_fill_ratio;
    float environment_intensity;
    std::array<float, 4> game_fill_color;
    std::array<float, 4> zprepass_alpha;
    bool mirror_mix_v;
    RoomProbeCubeCull cull;
    float alpha_cutoff;
    float skin_up;
};

struct RoomProbeOpacity {
    uint32_t width, height;
    // Each original BC4 UNORM mip is in tightly packed Vulkan block order.
    std::vector<std::vector<uint8_t>> mips;
    std::string texture_archive;
};

struct RoomProbeOpaqueSource {
    Mesh geometry;
    RoomProbeOpaqueMaterial material;
    Texture albedo, normal, mix;
    // The wall and first two profiles use RGBB for Mix. Cutout foliage reads
    // the RG channels of its RG01 Mix view and uses a separate RRRR opacity view.
    std::array<std::string, 3> texture_archives;
    std::optional<RoomProbeOpacity> opacity;
    std::vector<std::array<float, 4>> vertex_colors;
    // The wood-fence program samples the same Mix resource again at authored UV1.
    std::vector<std::array<float, 2>> secondary_texcoords;
};

}  // namespace native_scene
