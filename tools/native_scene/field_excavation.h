#pragma once

#include <string_view>

namespace native_scene::field_excavation {

inline constexpr std::string_view hole_archive = "UnitIconHole";
inline constexpr std::string_view hole_open = "UnitIconHoleOn";
inline constexpr std::string_view hole_closed = "UnitIconHoleOff";

inline constexpr std::string_view archive(std::string_view model) {
    return model == hole_open || model == hole_closed ? hole_archive : std::string_view{};
}

}
