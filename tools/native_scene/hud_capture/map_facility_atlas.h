#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace native_scene::map_facility_atlas {

inline constexpr uint32_t texture = 0x75000000;

inline constexpr std::array<std::string_view, 17> pictures{
    "BuildingIconAirport00^z", "BuildingIconAirport01^z", "BuildingIconAirport02^z", "BuildingIconAirport03^z",
    "BuildingIconCamp00^z", "BuildingIconHotel00^q",
    "BuildingIconMuseum00^z", "BuildingIconMuseum01^z", "BuildingIconMuseum02^z", "BuildingIconOffice00^z",
    "BuildingIconShop00^z", "BuildingIconShop01^z", "BuildingIconShop02^z", "BuildingIconTailor00^z",
    "BuildingIconWork^z", "MapBuildingBtnBase^s", "MapBuildingBtnLine^s",
};
inline constexpr size_t illustrations = 15;
inline constexpr uint32_t columns = 3, width = columns * 322, height = 5 * 258 + 172;

constexpr std::array<uint32_t, 4> cell(size_t index) {
    if (index < illustrations)
        return {1 + uint32_t(index % columns) * 322, 1 + uint32_t(index / columns) * 258, 320, 256};
    return {1 + uint32_t(index - illustrations) * 322, 1 + 5 * 258, 320, 170};
}

constexpr std::array<float, 4> uv(size_t index) {
    const auto [x, y, w, h] = cell(index);
    return {float(x) / width, float(y) / height, float(x + w) / width, float(y + h) / height};
}

}  // namespace native_scene::map_facility_atlas
