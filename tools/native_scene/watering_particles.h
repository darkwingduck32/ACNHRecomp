#pragma once

#include <cstdint>
#include <string_view>

namespace native_scene::watering_particles {

inline constexpr std::string_view name = "Joro_Shower";
inline constexpr uint32_t ordinal = 0x345;
inline constexpr uint32_t program = 0xd1;
inline constexpr uint64_t mask = 0x01d94269;

inline constexpr std::string_view damp_name = "Joro_Damp";
inline constexpr std::string_view special_damp_name = "Joro_DampSp";
inline constexpr uint32_t damp_ordinal = 0x343, special_damp_ordinal = 0x344;
inline constexpr uint32_t damp_program = 0x3fe, damp_model_index = 39;
inline constexpr uint64_t damp_model = 0x0643917full;

inline constexpr std::string_view water_splash_name = "Joro_WaterSplash";
inline constexpr uint32_t water_splash_ordinal = 0x346;
inline constexpr uint32_t water_splash_program = 0x45, water_ring_program = 0x0c;
inline constexpr uint64_t water_ring_mask = 0xc4dcf72bull;

}
