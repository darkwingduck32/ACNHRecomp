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
    uint64_t palette = UINT64_MAX;
};

inline constexpr uint64_t model_id = 0xb13ad306;
inline constexpr uint32_t model_index = 111;
inline constexpr std::array effects{
    Effect{"Tree_FallLeafBamboo",          0x57d, 0x3e3, 3, 2, 5, 0xcb75d560, 0xd9975692, 0xc316f3ab},
    Effect{"Tree_FallLeafBamboo_Snow",     0x57e, 0x3e4, 3, 2, 5, 0x8d7a8057, 0x8d7a8077},
    Effect{"Tree_FallLeafBambooLoop",      0x57f, 0x3e5, 3, 2, 5, 0xcb75d560, 0xd9975692, 0xc316f3ab},
    Effect{"Tree_FallLeafBambooLoop_Snow", 0x580, 0x3e6, 3, 2, 5, 0x8d7a8057, 0x8d7a8077},
    Effect{"Tree_FallLeafCed",             0x581, 0x3e3, 2, 2, 5, 0xf58e1ea9, 0x1065bf0f, 0x75c4f228},
    Effect{"Tree_FallLeafCed_Snow",        0x582, 0x3e4, 4, 1, 5, 0x6dec7369, 0x6a4fa1c9},
    Effect{"Tree_FallLeafCedLoop",         0x583, 0x3e5, 2, 2, 5, 0xf58e1ea9, 0x1065bf0f, 0x75c4f228},
    Effect{"Tree_FallLeafCedLoop_Snow",    0x584, 0x3e6, 4, 1, 5, 0x6dec7369, 0x6a4fa1c9},
    Effect{"Tree_FallLeafOrk",             0x585, 0x3e3, 3, 3, 5, 0x2375a631, 0x5388ec2f, 0x05624e62},
    Effect{"Tree_FallLeafOrk_Snow",        0x586, 0x3e4, 3, 3, 5, 0x1e0adac5, 0x27ddea34},
    Effect{"Tree_FallLeafOrkLoop",         0x587, 0x3e5, 3, 3, 5, 0x2375a631, 0x5388ec2f, 0x05624e62},
    Effect{"Tree_FallLeafOrkLoop_Snow",    0x588, 0x3e6, 3, 3, 5, 0x1e0adac5, 0x27ddea34},
    Effect{"Tree_FallLeafPalm",            0x589, 0x3e3, 3, 1, 5, 0x088b4dbc, 0xdd97f5ee, 0x35ff375d},
    Effect{"Tree_FallLeafPalm_Snow",       0x58a, 0x3e4, 3, 1, 5, 0xf218977b, 0xf218979b},
    Effect{"Tree_FallLeafPalmLoop",        0x58b, 0x3e5, 3, 1, 5, 0x088b4dbc, 0xdd97f5ee, 0x35ff375d},
    Effect{"Tree_FallLeafPalmLoop_Snow",   0x58c, 0x3e6, 3, 1, 5, 0xf218977b, 0xf218979b},
    Effect{"Tree_FallLeafSakura",         0x58d, 0x3e1, 1, 1, 4, 0x73086d7b, 0x25537d41},
    Effect{"Tree_FallLeafSakuraLoop",     0x58e, 0x3e2, 1, 1, 4, 0x73086d7b, 0x25537d41},
};

inline constexpr const Effect* named(std::string_view name) {
    const auto found = std::ranges::find(effects, name, &Effect::name);
    return found == effects.end() ? nullptr : &*found;
}

} // namespace native_scene::tree_leaf_particles
