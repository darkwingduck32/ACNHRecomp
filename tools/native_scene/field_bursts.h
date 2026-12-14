#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace native_scene::field_bursts {

struct Profile {
    std::string_view name;
    uint32_t ordinal;
    uint32_t program;
    uint64_t texture;
    uint32_t sampling;
};

inline constexpr std::array profiles{
    Profile{"Mov_Smoke",      0x427, 0x1ae, 0x1adbd3e8, 0x0202},
    Profile{"Mov_SmokeGrass", 0x429, 0x1ae, 0x1adbd3e8, 0x0202},
    Profile{"Mov_SmokeSoil",  0x432, 0x1ae, 0x1adbd3e8, 0x0202},
    Profile{"Net_StopSmoke",  0x444, 0x1b8, 0x1adbd3eb, 0x0101},
};

inline constexpr const Profile* named(std::string_view name) {
    for (const auto& profile : profiles)
        if (profile.name == name) return &profile;
    return nullptr;
}

}
