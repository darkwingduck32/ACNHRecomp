#pragma once

#include "shovel_opening.h"

#include <array>
#include <cstdint>
#include <string_view>

namespace native_scene::shovel_contact {

struct Effect {
    std::string_view name;
    uint32_t ordinal;
    uint32_t program;
    uint64_t mask;
    uint64_t secondary;
    const shovel_opening::Model& model;
};

inline constexpr shovel_opening::Model stamp_dome{0xf7c44086, 38, 288, "hemisphere", "pCube1__lambert2"};

// The title supplies terrain tint and birth state. These original bindings are identical across its six terrain choices.
inline constexpr std::array effects{
    Effect{"Scp_BuryGrass", 0x4dd, 0x47c, 0x1adbd3e7, UINT64_MAX, shovel_opening::dust_sphere},
    Effect{"Scp_BuryStampGrass", 0x4e5, 0x3d1, 0x1adbd3e3, 0x1fb1bad1, stamp_dome},
};

inline constexpr const Effect* find(uint32_t ordinal) {
    if (ordinal == 0x4dd || (ordinal >= 0x4e0 && ordinal <= 0x4e4)) return &effects[0];
    if (ordinal >= 0x4e5 && ordinal <= 0x4ea) return &effects[1];
    return nullptr;
}

inline constexpr const Effect* find(std::string_view name) {
    for (const auto& effect : effects)
        if (effect.name == name) return &effect;
    return nullptr;
}

}
