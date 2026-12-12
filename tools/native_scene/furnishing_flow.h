#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace native_scene::furnishing_flow {

struct Effect {
    std::string_view name;
    uint32_t ordinal, model_index;
    uint64_t model_id;
    std::string_view model, shape;
    uint32_t index_count;
};

inline constexpr std::array effects{
    Effect{"Ftr_BambooSomen", 281, 46, 0x05079664, "bamboosomen", "Somen_low__mSomen", 1296},
    Effect{"Ftr_BathHinoki", 285, 48, 0x5c8c4292, "ftr_bathhinoki", "pPlane1__lambert2", 480},
};
inline constexpr uint32_t program = 0x534;
inline constexpr std::array<std::string_view, 3> textures{"spheremap00", "noiz05", "noiz01"};
inline constexpr std::array<uint64_t, 3> texture_ids{0x7b3bb8b5, 0x384b9aeb, 0xc2e96d57};
inline constexpr std::array<uint32_t, 3> sampling{0x01000101, 0x0101, 0x0101};

inline constexpr const Effect* find(std::string_view name) {
    for (const auto& effect : effects)
        if (effect.name == name) return &effect;
    return nullptr;
}

}  // namespace native_scene::furnishing_flow
