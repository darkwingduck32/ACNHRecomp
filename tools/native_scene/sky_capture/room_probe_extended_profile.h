#pragma once

#include "room_probe_opaque_asset.h"
#include "room_probe_opaque_ranges.h"

#include <algorithm>
#include <iterator>
#include <optional>

namespace native_scene {

inline std::optional<RoomProbeOpaqueProfile> room_probe_extended_profile(RoomProbeOpaqueAssetKey key) {
    if (key.archive != "IdrMuseumInsect_0") return {};
    struct Entry {
        std::string_view model;
        uint32_t shape;
        RoomProbeOpaqueProfile profile;
    };
    constexpr auto wall = RoomProbeOpaqueProfile::wall_surface;
    constexpr auto foliage = RoomProbeOpaqueProfile::cutout_foliage;
    constexpr auto fence = RoomProbeOpaqueProfile::wood_fence;
    constexpr Entry verified[]{
        {"IdrMuseumInsect0DV00", 5, wall},
        {"IdrMuseumInsect0DV01", 1, wall},
        {"IdrMuseumInsect0DV02", 6, wall},
        {"IdrMuseumInsect0Structure03", 2, wall},
        {"IdrMuseumInsect0DV01", 9, foliage},
        {"IdrMuseumInsect_0", 4, foliage},
        {"IdrMuseumInsect_0", 3, fence},
        {"IdrMuseumInsect0Structure01", 2, fence},
    };
    const auto found = std::ranges::find_if(verified, [&](const Entry& entry) {
        return entry.model == key.model && entry.shape == key.shape;
    });
    return found == std::end(verified) ? std::nullopt : std::optional{found->profile};
}

inline bool valid_room_probe_opaque_profile(RoomProbeOpaqueAssetKey key, const RoomProbeOpaqueSource& source) {
    const auto& material = source.material;
    const auto expected = room_probe_extended_profile(key);
    if (expected == RoomProbeOpaqueProfile::wood_fence)
        return material.profile == *expected && material.cull == RoomProbeCubeCull::back &&
            material.force_alpha == 1.f && material.zprepass_alpha[0] == 1.f && material.metalness == 0.f &&
            material.alpha_cutoff == 0.f && !material.mirror_mix_v && !source.opacity && source.vertex_colors.empty() &&
            source.secondary_texcoords.size() == source.geometry.positions.size() &&
            std::ranges::all_of(source.secondary_texcoords, [](const auto& uv) {
                return std::ranges::all_of(uv, [](float lane) { return lane >= 0.f && lane <= 1.f; });
            });
    if (!source.secondary_texcoords.empty()) return false;
    if (!expected)
        return (material.profile == RoomProbeOpaqueProfile::room_surface || material.profile == RoomProbeOpaqueProfile::room_detail) &&
            material.cull == RoomProbeCubeCull::back && !source.opacity && source.vertex_colors.empty();
    if (material.profile != *expected || material.force_alpha != 1.f || material.zprepass_alpha[0] != 1.f ||
        material.metalness != 0.f || material.mirror_mix_v) return false;
    if (*expected == RoomProbeOpaqueProfile::wall_surface)
        return material.cull == RoomProbeCubeCull::back && !source.opacity && material.alpha_cutoff == 0.f &&
            source.vertex_colors.size() == source.geometry.positions.size() &&
            std::ranges::all_of(source.vertex_colors, [](const auto& color) {
                return std::ranges::all_of(color, [](float lane) { return lane >= 0.f && lane <= 1.f; });
            });
    return material.cull == RoomProbeCubeCull::none && source.vertex_colors.empty() && source.opacity &&
        material.alpha_cutoff == .5f && material.skin_up == 1.5f;
}

constexpr bool room_probe_uses_black_ground(RoomProbeOpaqueProfile profile) {
    return profile == RoomProbeOpaqueProfile::wall_surface || profile == RoomProbeOpaqueProfile::cutout_foliage ||
        profile == RoomProbeOpaqueProfile::wood_fence;
}

}  // namespace native_scene
