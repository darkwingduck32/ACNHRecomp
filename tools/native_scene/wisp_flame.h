#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace native_scene::wisp_flame {

inline constexpr std::string_view model = "Npc_GstWispMini";
inline constexpr uint32_t ordinal = 1121, program = 0x49f, model_index = 41;
inline constexpr uint64_t geometry = 0x2a368917;
inline constexpr std::array<std::string_view, 3> textures{"pattern", "gstwispmini", "gradation00"};
inline constexpr std::array<uint64_t, 3> texture_ids{0x62dcecb4, 0x4add7ce4, 0xdf70f86d};
inline constexpr std::array<uint32_t, 3> sampling{0x0101, 0x0202, 0x0202};

}  // namespace native_scene::wisp_flame
