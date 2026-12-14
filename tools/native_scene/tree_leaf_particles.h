#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <string_view>

namespace native_scene::tree_leaf_particles {

struct Effect {
    std::string_view name;
    uint32_t ordinal, program, columns, rows, scale_keys;
    uint64_t albedo, normal;
};

inline constexpr uint64_t model_id = 0xb13ad306;
inline constexpr uint32_t model_index = 111;
inline constexpr std::array effects{
    Effect{"Tree_FallLeafBamboo_Snow",     0x57e, 0x3e4, 3, 2, 5, 0x8d7a8057, 0x8d7a8077},
    Effect{"Tree_FallLeafBambooLoop_Snow", 0x580, 0x3e6, 3, 2, 5, 0x8d7a8057, 0x8d7a8077},
    Effect{"Tree_FallLeafCed_Snow",        0x582, 0x3e4, 4, 1, 5, 0x6dec7369, 0x6a4fa1c9},
    Effect{"Tree_FallLeafCedLoop_Snow",    0x584, 0x3e6, 4, 1, 5, 0x6dec7369, 0x6a4fa1c9},
    Effect{"Tree_FallLeafOrk_Snow",        0x586, 0x3e4, 3, 3, 5, 0x1e0adac5, 0x27ddea34},
    Effect{"Tree_FallLeafOrkLoop_Snow",    0x588, 0x3e6, 3, 3, 5, 0x1e0adac5, 0x27ddea34},
    Effect{"Tree_FallLeafPalm_Snow",       0x58a, 0x3e4, 3, 1, 5, 0xf218977b, 0xf218979b},
    Effect{"Tree_FallLeafPalmLoop_Snow",   0x58c, 0x3e6, 3, 1, 5, 0xf218977b, 0xf218979b},
    Effect{"Tree_FallLeafSakura",         0x58d, 0x3e1, 1, 1, 4, 0x73086d7b, 0x25537d41},
    Effect{"Tree_FallLeafSakuraLoop",     0x58e, 0x3e2, 1, 1, 4, 0x73086d7b, 0x25537d41},
};

inline constexpr const Effect* named(std::string_view name) {
    const auto found = std::ranges::find(effects, name, &Effect::name);
    return found == effects.end() ? nullptr : &*found;
}

} // namespace native_scene::tree_leaf_particles
