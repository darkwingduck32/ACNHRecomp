#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <string_view>

namespace native_scene::flower_contact {

struct Family {
    std::string_view asset;
    uint32_t first, last, program;
    uint64_t albedo, normal, palette;
    uint64_t model;
    uint32_t model_index;
    std::string_view model_name, shape;
};

inline constexpr std::array families{
    Family{"Flw_AnemoneSplash00", 0xc7, 0xcc, 0x58b, 0xc2c581be, 0xc1913be8, 0x14174388, 0xabaaa3e8, 18, "corn00", "BiCorn00__PrimitiveMap"},
    Family{"Flw_CosmosSplash00", 0xcd, 0xd2, 0x58b, 0x979897ff, 0x9d3492cd, 0x9d3491ed, 0xabaaa3e8, 18, "corn00", "BiCorn00__PrimitiveMap"},
    Family{"Flw_HyacinthSplash00", 0xd8, 0xde, 0x4b1, 0x79890cf1, 0x343a231b, 0x343a23fb, 0x665bbab2, 42, "corn02", "pCylinder1__lambert1"},
    Family{"Flw_LilySplash00", 0xdf, 0xe4, 0x58b, 0x10b6edc9, 0x0b1af47b, 0x0b1af35b, 0xabaaa3e8, 18, "corn00", "BiCorn00__PrimitiveMap"},
    Family{"Flw_MumSplash00", 0xe5, 0xea, 0x58b, 0x908951a4, 0x3b9abe3e, 0x3f378fde, 0xabaaa3e8, 18, "corn00", "BiCorn00__PrimitiveMap"},
    Family{"Flw_PansySplash00", 0xeb, 0xf0, 0x58b, 0x1d9621f6, 0xc16deb4c, 0xc77348ac, 0xabaaa3e8, 18, "corn00", "BiCorn00__PrimitiveMap"},
    Family{"Flw_RoseSplash00", 0xf1, 0xf8, 0x58b, 0xa9548cc4, 0xa3b88ff6, 0xa3b890d6, 0xabaaa3e8, 18, "corn00", "BiCorn00__PrimitiveMap"},
    Family{"Flw_TulipSplash00", 0xfb, 0x101, 0x58b, 0x9ed70825, 0xfaff3eaf, 0x4d85464f, 0xabaaa3e8, 18, "corn00", "BiCorn00__PrimitiveMap"},
};

inline constexpr const Family* find(uint32_t ordinal) {
    if (ordinal < families.front().first || ordinal > families.back().last) return nullptr;
    const auto entry = std::ranges::find_if(families, [&](const auto& family) {
        return ordinal >= family.first && ordinal <= family.last;
    });
    return entry == families.end() ? nullptr : &*entry;
}

inline constexpr const Family* find(std::string_view asset) {
    const auto entry = std::ranges::find(families, asset, &Family::asset);
    return entry == families.end() ? nullptr : &*entry;
}

} // namespace native_scene::flower_contact
