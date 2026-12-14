#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace native_scene::fountain_effects {

enum class Layer : uint32_t { jet, sheet, ring, noisy_ring, elevated_sheet, column, spray_ring };
inline constexpr size_t layer_count = 4;

struct Material {
    Layer layer;
    uint32_t program;
    size_t emitter;
    std::array<std::string_view, 3> textures;
    std::array<uint64_t, 3> texture_ids;
    uint32_t model_index{}, index_count{};
    uint64_t model_id{};
    std::string_view model{};
    std::string_view shape{};
    uint64_t emission_mesh = UINT64_MAX;
};

inline constexpr uint64_t unbound = UINT64_MAX;
inline constexpr Material jet{
    Layer::jet, 0x4f5, 2, {"pattern", "tex_watercolor02", "spheremap00"}, {0x62dcecb4, 0x5437a3ac, 0x7b3bb8b5},
    78, 360, 0xd0b02c97, "ripple05", "pCylinder1__lambert1",
};
inline constexpr Material sheet{
    Layer::sheet, 0x4f4, 3, {"pattern", "noiz01", "spheremap00"}, {0x62dcecb4, 0xc2e96d57, 0x7b3bb8b5},
    79, 1920, 0x2e08b7fc, "ripple04", "pCylinder1__lambert1",
};
inline constexpr Material ring{Layer::ring, 0x114, 0, {"ring03"}, {0xa2be061, unbound, unbound}};
inline constexpr Material noisy_ring{
    Layer::noisy_ring, 0x118, 1, {"ring03", "noiz01"}, {0xa2be061, 0xc2e96d57, unbound},
};
inline constexpr Material elevated_sheet{
    Layer::elevated_sheet, 0x4f4, 4, sheet.textures, sheet.texture_ids,
    sheet.model_index, sheet.index_count, sheet.model_id, sheet.model, sheet.shape,
};
inline constexpr Material lower_sheet{
    Layer::sheet, 0x4f3, 3, sheet.textures, sheet.texture_ids,
    sheet.model_index, sheet.index_count, sheet.model_id, sheet.model, sheet.shape,
};
inline constexpr Material spray_ring{
    Layer::spray_ring, 0x117, 1, {"ring03", "noiz00_fi"}, {0xa2be061, 0x2af8ad22, unbound},
};
inline constexpr Material column{
    Layer::column, 0x393, 2, {"spheremap00", "noiz06_nml", "noiz01"}, {0x7b3bb8b5, 0x51416fb4, 0xc2e96d57},
    80, 432, 0x663aadc8, "ftr_fountainsquare_waterpiller", "polySurface7__lambert2", 0xc1cb4c42,
};

constexpr Material with_emission_mesh(Material material, uint64_t emission_mesh) {
    material.emission_mesh = emission_mesh;
    return material;
}

inline constexpr Material square_jet = with_emission_mesh(jet, 0xe9414b58);
inline constexpr Material square_ring = with_emission_mesh(ring, 0xe9414b58);
inline constexpr Material square_noisy_ring = with_emission_mesh(noisy_ring, 0xe9414b58);
inline constexpr Material plaza_spray_ring{
    Layer::spray_ring, 0x117, 0, spray_ring.textures, spray_ring.texture_ids,
};
inline constexpr Material plaza_floor_ring{
    .layer = Layer::ring, .program = 0x114, .emitter = 4, .textures = ring.textures, .texture_ids = ring.texture_ids,
    .emission_mesh = 0x8586510a,
};

struct Effect {
    std::string_view name;
    uint32_t ordinal;
    std::array<const Material*, layer_count> layers;

    constexpr bool supports(uint32_t layer) const {
        return layer < layers.size() && layers[layer];
    }
};

inline constexpr std::array effects{
    Effect{"Ftr_Fountain", 446, {&jet, &sheet, &ring, &noisy_ring}},
    Effect{"Ftr_FountainSp", 447, {&lower_sheet, &elevated_sheet, nullptr, &spray_ring}},
    Effect{"Ftr_FountainSquare", 448, {&square_jet, nullptr, &square_ring, &square_noisy_ring}},
    Effect{"Ftr_FountainSquareSp", 449, {&column, nullptr, &plaza_floor_ring, &plaza_spray_ring}},
};

inline const Effect* named(std::string_view name) {
    const auto match = std::ranges::find(effects, name, &Effect::name);
    return match == effects.end() ? nullptr : &*match;
}

inline bool supports(std::string_view name, uint32_t layer) {
    const auto* effect = named(name);
    return effect && effect->supports(layer);
}

}  // namespace native_scene::fountain_effects
