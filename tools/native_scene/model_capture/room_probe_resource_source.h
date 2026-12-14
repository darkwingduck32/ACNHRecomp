#pragma once

#include "../room_probe_scene.h"
#include "room_probe_cluster_source.h"

namespace native_scene {

// 3.0.3 cube scheduler sets up its embedded draw context at main+0x398ec28.
// main+0x38ee4d4..0x38ee628 selects these original fallback table entries.
inline constexpr std::array<uint8_t, 43> room_probe_default_samplers{
    24, 25, 25, 25, 7, 3, 7, 7, 7, 2, 2, 7, 7, 2, 10, 7, 2, 2, 23, 7, 7, 5,
    10, 2, 2, 2, 2, 2, 2, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24,
};

template<class Reader>
std::optional<uint32_t> read_room_probe_resource_flags(uint64_t module, uint64_t draw_context, const Reader& read) {
    constexpr uint64_t cube_context_offset = 0xc8;
    if (!module || draw_context <= cube_context_offset) return {};
    const uint64_t cube_owner = draw_context - cube_context_offset;
    const auto load = [&](auto& output, uint64_t address) { return read(&output, address, sizeof(output)); };
    uint64_t cube_type{}, draw_callback{}, registry{}, fallback_table{}, fallback_type{};
    if (!load(cube_type, cube_owner) || cube_type != module + 0x4a70ac8 ||
        !load(draw_callback, cube_owner + 0xd98) || draw_callback ||
        !load(registry, module + 0x4ab31c8) || registry != module + 0x59e9110 ||
        !load(fallback_table, registry) || !fallback_table ||
        !load(fallback_type, fallback_table) || fallback_type != module + 0x4a68210)
        return {};

    // main+0x152254c assigns the projected room atlas sampler to slot 21 of
    // bank zero's cube. main+0x398ed38 copies that override into this context.
    // The native cube writers bind their own previous atlas for this role.
    constexpr size_t prior_atlas_slot = 21;
    const auto original_prior_atlas = [&](uint64_t sampler) {
        constexpr uint64_t sampler_offset = 0x2b0;
        if (sampler <= sampler_offset) return false;
        const uint64_t publisher = sampler - sampler_offset;
        uint64_t publisher_type{}, texture_data{};
        std::array<float, 2> dimensions{};
        uint32_t mip_levels{};
        if (!load(publisher_type, publisher) || publisher_type != module + 0x48b4270 ||
            !load(texture_data, publisher + 0x2a8) || !texture_data ||
            !load(dimensions, publisher + 0x67c) || dimensions != std::array{512.f, 256.f} ||
            !load(mip_levels, publisher + 0x684) || mip_levels != 6) return false;

        uint64_t service_slot{}, services{}, environment{}, bank{}, selected_cube{};
        return load(service_slot, module + 0x4ab2200) && service_slot &&
            load(services, service_slot) && services && load(environment, services + 0x58) && environment &&
            load(bank, environment + 0xe88) && bank && load(selected_cube, bank + 0x4ac8) && selected_cube == cube_owner;
    };
    std::array<uint64_t, 26> originals{};
    std::array<uint64_t, room_probe_default_samplers.size()> authored{}, active{};
    if (!load(originals, fallback_table + 8) ||
        !load(authored, cube_owner + 0xda0) || !load(active, draw_context + 0x20)) return {};
    for (size_t slot = 0; slot < room_probe_default_samplers.size(); ++slot) {
        const auto expected = originals[room_probe_default_samplers[slot]];
        if (!expected) return {};
        if (active[slot] == expected && (!authored[slot] || authored[slot] == expected)) continue;
        if (slot != prior_atlas_slot || active[slot] != authored[slot] || !original_prior_atlas(authored[slot])) return {};
    }

    constexpr uint64_t sampler_comparison = 0xcb, sampler_flags = 0xd8;
    const auto regular = [&](uint64_t sampler) {
        uint8_t flags{};
        return load(flags, sampler + sampler_flags) && !(flags & 4);
    };
    const auto comparison_always = [&](uint64_t sampler) {
        uint8_t flags{}, operation{};
        // The original constructor enables compare mode at +0xd8 and writes
        // CompareFunc::Always (8) at +0xcb for the depth-shadow fallbacks.
        return load(flags, sampler + sampler_flags) && (flags & 4) &&
            load(operation, sampler + sampler_comparison) && operation == 8;
    };
    const auto black = originals[2], white = originals[7];
    if (black == white || black == originals[24] || white == originals[24] ||
        black == originals[25] || white == originals[25]) return {};
    uint32_t flags = 0;
    if (regular(black)) flags |= room_probe_black_ground;
    if (regular(white)) flags |= room_probe_white_ao | room_probe_projector_disabled;
    if (comparison_always(originals[24]) && comparison_always(originals[25])) flags |= room_probe_depth_always;
    if (read_room_probe_local_lights_dark(module, read).value_or(false)) flags |= room_probe_local_lights_dark;
    return flags;
}

}  // namespace native_scene
