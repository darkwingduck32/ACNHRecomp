#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace native_scene::furnishing_visibility {

struct Profile {
    std::string_view model;
    uint16_t bones, shapes;
};

// Original BFRES resources with authored bone-visibility animations.
inline constexpr std::array profiles{
    Profile{"FtrBambooSurprisedbox", 7, 3},
    Profile{"FtrFishSuppon", 6, 3},
    Profile{"FtrHaniwaMelody12", 7, 3},
    Profile{"FtrMarioFablic", 7, 3},
    Profile{"FtrMarioGold", 6, 1},
    Profile{"FtrMarioRock", 6, 3},
    Profile{"FtrQuizTable", 6, 4},
    Profile{"FtrSplatoonGoldikura", 7, 4},
    Profile{"FtrZeldaHeart", 6, 1},
    Profile{"FtrZeldaRupee", 6, 1},
};

inline const Profile* profile(std::string_view model) {
    for (const auto& candidate : profiles)
        if (candidate.model == model) return &candidate;
    return nullptr;
}

// Bit 28 denotes a part mask only on the 0x9 high nibble. Water-only
// anchors use both bits 28 and 29 (0xb), and shoreline revisions use 0xc.
inline constexpr uint32_t tag = 0x10000000u, dynamic_bit = 0x80000000u;
inline constexpr uint32_t shift = 24, mask_bits = 15u << shift;
inline constexpr uint32_t index_mask = (1u << shift) - 1;

inline bool tagged(uint32_t mesh) {
    return (mesh & 0xf0000000u) == (dynamic_bit | tag);
}

inline std::optional<uint32_t> reference(uint32_t asset, uint32_t mask) {
    if ((asset & ~(dynamic_bit | index_mask)) || !(asset & dynamic_bit) || !mask || mask > 15)
        return {};
    return asset | tag | (mask << shift);
}

inline uint32_t asset_index(uint32_t mesh) {
    return mesh & (tagged(mesh) ? index_mask : ~dynamic_bit);
}

inline uint32_t mask(uint32_t mesh) {
    return tagged(mesh) ? (mesh & mask_bits) >> shift : 0;
}

inline bool visible(uint32_t mask, uint32_t shape) {
    return !mask || (shape < 4 && (mask & (1u << shape)));
}

}
