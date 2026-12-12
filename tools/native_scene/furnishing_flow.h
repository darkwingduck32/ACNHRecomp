#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace native_scene::furnishing_flow {

enum Material : uint32_t { stream, ring, splash, steam, shutoff, material_count };

struct Effect {
    std::string_view name;
    uint32_t ordinal, model_index;
    uint64_t model_id;
    std::string_view model, shape;
    uint32_t index_count;
    uint32_t ring_emitter, splash_emitter, splash_program;
    std::optional<uint32_t> steam_emitter{};
    std::optional<uint32_t> shutoff_ordinal{};

    constexpr bool supports(uint32_t material) const {
        return material < steam || (material == steam && steam_emitter.has_value()) ||
               (material == shutoff && shutoff_ordinal.has_value());
    }
};

inline constexpr std::array effects{
    Effect{"Ftr_BambooSomen", 281, 46, 0x05079664, "bamboosomen", "Somen_low__mSomen", 1296, 1, 2, 0x514},
    Effect{"Ftr_BathHinoki", 285, 48, 0x5c8c4292, "ftr_bathhinoki", "pPlane1__lambert2", 480, 2, 1, 0x512, 3, 286},
};
inline constexpr uint32_t program = 0x534;
inline constexpr uint32_t shutoff_program = 0x536;
inline constexpr uint64_t shutoff_mask = 0xf35bd7ed;
inline constexpr std::string_view shutoff_effect = "Ftr_BathHinokiOff";
inline constexpr uint32_t ring_program = 0x10b;
inline constexpr uint64_t ring_noise = 0x2041f8bc, ring_mask = 0x0a2be061, splash_mask = 0x1be03f71;
inline constexpr uint32_t splash_model_index = 18;
inline constexpr uint64_t splash_model_id = 0xabaaa3e8;
inline constexpr uint32_t steam_program = 0x3a;
inline constexpr uint64_t steam_noise = 0xc2e96d57, steam_mask = 0x1adbd3eb;
inline constexpr std::array<std::string_view, 3> textures{"spheremap00", "noiz05", "noiz01"};
inline constexpr std::array<uint64_t, 3> texture_ids{0x7b3bb8b5, 0x384b9aeb, 0xc2e96d57};
inline constexpr std::array<uint32_t, 3> sampling{0x01000101, 0x0101, 0x0101};

inline constexpr const Effect* find(std::string_view name) {
    for (const auto& effect : effects)
        if (effect.name == name) return &effect;
    return nullptr;
}

inline constexpr bool supports(std::string_view name, uint32_t material) {
    const auto* effect = find(name);
    return effect && effect->supports(material);
}

}  // namespace native_scene::furnishing_flow
