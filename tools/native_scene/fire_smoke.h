#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace native_scene::fire_smoke {

// The smoke emitters use the same authored quad and two maps through all three fire states.
inline constexpr std::string_view asset = "Ftr_Campfire";
inline constexpr uint32_t asset_ordinal = 304;
inline constexpr uint64_t shape_mask = 0x1adbd3eb, noise_mask = 0xc2e96d57;
inline constexpr uint32_t steady = 0x183, ignition = 0x231;
inline constexpr uint32_t extinguish = 0x22e, extinguish_trailing = 0x22d;
inline constexpr std::array<uint32_t, 6> sets{297, 298, 299, 304, 305, 306};

constexpr bool has_threshold(uint32_t program) {
    return program == extinguish || program == extinguish_trailing;
}

constexpr bool supports(uint32_t program) {
    return program == steady || program == ignition || has_threshold(program);
}

} // namespace native_scene::fire_smoke
