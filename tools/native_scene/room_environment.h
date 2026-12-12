#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace native_scene::room_environment {

inline constexpr std::string_view archive = "RoomMdlEnv";
inline constexpr std::string_view studio = "IdrObjOfficeDemoWindowEnv";
inline constexpr std::array<std::string_view, 3> times{"Afternoon", "Night", "Twilight"};
inline constexpr std::array<std::string_view, 3> weather{"Cloudy", "Rainy", "Sunny"};
inline constexpr std::array<std::string_view, 4> seasons{"Autumn", "Spring", "Summer", "Winter"};
inline constexpr auto texture_count = times.size() * weather.size() * seasons.size();

inline bool model(std::string_view name) { return name == studio || name == archive; }

inline std::optional<uint8_t> texture_index(std::string_view name) {
    if (!name.starts_with("mEnv_") || !name.ends_with("_Alb")) return {};
    name.remove_prefix(5);
    name.remove_suffix(4);
    for (uint8_t time = 0; time < times.size(); ++time) {
        if (!name.starts_with(times[time])) continue;
        name.remove_prefix(times[time].size());
        for (uint8_t condition = 0; condition < weather.size(); ++condition) {
            if (!name.starts_with(weather[condition])) continue;
            name.remove_prefix(weather[condition].size());
            for (uint8_t season = 0; season < seasons.size(); ++season)
                if (name == seasons[season]) return static_cast<uint8_t>((time * weather.size() + condition) * seasons.size() + season);
            return {};
        }
        return {};
    }
    return {};
}

inline std::string texture_name(uint8_t index) {
    if (index >= texture_count) return {};
    const auto season = index % seasons.size();
    const auto condition = (index / seasons.size()) % weather.size();
    const auto time = index / (weather.size() * seasons.size());
    std::string name = "mEnv_";
    name.append(times[time]).append(weather[condition]).append(seasons[season]).append("_Alb");
    return name;
}

inline std::array<uint8_t, 4> textures(uint32_t binding) {
    return {uint8_t(binding), uint8_t(binding >> 8), uint8_t(binding >> 16), uint8_t(binding >> 24)};
}

}  // namespace native_scene::room_environment
