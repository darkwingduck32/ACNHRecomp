#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace native_scene {

inline constexpr size_t room_probe_cluster_tiles = 256;
inline constexpr size_t room_probe_cluster_lights = 512;

template<class Reader>
std::optional<bool> read_room_probe_cluster_dark(uint64_t module, uint64_t cluster, const Reader& read) {
    // main+0x14f8fb0 copies the evaluated lists and light records into User1.
    const auto load = [&](auto& output, uint64_t address) { return read(&output, address, sizeof(output)); };
    uint64_t vtable{};
    std::array<uint64_t, 2> sources{};
    std::array<int32_t, 2> counts{};
    if (!cluster || !load(vtable, cluster) || vtable != module + 0x48b15d0 ||
        !load(sources, cluster + 0x290) || !sources[0] || !sources[1] || sources[0] == sources[1] ||
        !load(counts, cluster + 0x3b0) || counts[0] != static_cast<int32_t>(room_probe_cluster_tiles) ||
        counts[1] < 0 || static_cast<uint32_t>(counts[1]) > room_probe_cluster_lights) return {};

    std::array<std::array<int32_t, 8>, room_probe_cluster_tiles> tiles{};
    std::array<std::array<float, 4>, room_probe_cluster_lights> colors{};
    if (!load(tiles, sources[0]) || (counts[1] && !read(colors.data(), sources[1], size_t(counts[1]) * sizeof(colors[0]))))
        return {};
    std::array<uint64_t, 2> checked_sources{};
    std::array<int32_t, 2> checked_counts{};
    if (!load(checked_sources, cluster + 0x290) || checked_sources != sources ||
        !load(checked_counts, cluster + 0x3b0) || checked_counts != counts) return {};

    bool dark = true;
    for (const auto& tile : tiles) {
        if (tile[0] < 0 || tile[0] > 7) return {};
        for (int32_t i = 1; i <= tile[0]; ++i) {
            const auto index = tile[i];
            if (index < 0 || index >= counts[1]) return {};
            const auto& radiance = colors[index];
            dark &= radiance[0] == 0.f && radiance[1] == 0.f && radiance[2] == 0.f;
        }
    }
    return dark;
}

template<class Reader>
std::optional<bool> read_room_probe_local_lights_dark(uint64_t module, const Reader& read) {
    // The original evaluator clears and repopulates both scene slots at
    // main+0x14eba00..0x14ebad0. Check each registered slot before admission.
    const auto load = [&](uint64_t& output, uint64_t address) { return read(&output, address, sizeof(output)); };
    uint64_t service_slot{}, scene_services{}, scene_map{}, primary_scene{};
    if (!module || !load(service_slot, module + 0x4ab2200) || !service_slot ||
        !load(scene_services, service_slot) || !scene_services || !load(scene_map, scene_services + 0x50) || !scene_map ||
        !load(primary_scene, scene_map + 0x88) || !primary_scene)
        return {};
    bool dark = true;
    for (uint32_t slot = 0; slot < 2; ++slot) {
        uint64_t cluster{};
        if (!load(cluster, scene_map + 0x90 + 0x348 * slot)) return {};
        if (slot && !cluster) continue;
        const auto result = read_room_probe_cluster_dark(module, cluster, read);
        if (!result) return {};
        dark &= *result;
    }
    return dark;
}

}  // namespace native_scene
