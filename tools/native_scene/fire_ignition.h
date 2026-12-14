#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace native_scene::fire_ignition {

inline constexpr std::string_view asset = "Ftr_BonfireOn";
inline constexpr uint32_t asset_ordinal = 299;
inline constexpr uint64_t model_id = 0x7666a6dd;
inline constexpr uint32_t model_index = 15;
inline constexpr std::array textures{std::string_view{"fire_silhouette03"}, std::string_view{"noiz04"},
                                      std::string_view{"firecolor"}};
inline constexpr std::array<uint64_t, 3> texture_ids{0x412699b0, 0xdaf30f86, 0x27ca5299};
inline constexpr std::array<uint32_t, 3> sampling{0x0202, 0x0101, 0x0202};

inline constexpr uint32_t program(uint32_t ordinal) {
    if (ordinal == asset_ordinal) return 0x356;
    if (ordinal == 306) return 0x355;
    return 0;
}

}
