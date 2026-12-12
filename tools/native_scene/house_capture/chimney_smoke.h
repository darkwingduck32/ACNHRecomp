#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace native_scene::chimney_smoke {

inline constexpr std::string_view name = "Hus_SmokeNrm";
inline constexpr uint32_t ordinal = 0x32a, program = 0xa8;
inline constexpr std::array<std::string_view, 3> textures{"noiz00_fi", "smokenml", "smokenml"};
inline constexpr std::array<uint64_t, 3> texture_ids{0x2af8ad22, 0x703245d6, 0x703245d6};
inline constexpr std::array<uint32_t, 3> sampling{0x0101, 0x0202, 0x0202};
inline constexpr float depth_fade = 2.f, distance_limit = 200.f;
inline constexpr float initial_upward_velocity = .045f;
inline constexpr unsigned texture_side = 128, texture_stride = texture_side + 2;

}  // namespace native_scene::chimney_smoke
