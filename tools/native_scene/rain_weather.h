#pragma once

#include <cstdint>
#include <string_view>

namespace native_scene::rain_weather {

inline constexpr std::string_view name = "Env_Rain";
inline constexpr uint32_t ordinal = 0x27;
inline constexpr uint32_t program = 0x77;
inline constexpr uint64_t mask = 0xd4c62ba3;
inline constexpr uint32_t mask_sampling = 0x0101;

}
