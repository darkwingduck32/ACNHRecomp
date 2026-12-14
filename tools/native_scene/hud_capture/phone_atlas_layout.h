#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace native_scene::phone_atlas {
struct Cell { unsigned x, y, width, height; };
inline constexpr uint32_t runtime_texture = 0x60000000;
inline constexpr unsigned width = 2048, height = 1024;
inline constexpr Cell shell{0, 0, 580, 840}, tile{0, 844, 150, 150}, cursor{156, 844, 96, 96},
                      signal{280, 844, 88, 32}, battery{374, 844, 42, 42}, dot{422, 844, 64, 64},
                      unread{490, 844, 32, 32}, notice{528, 844, 32, 32}, page_selection{490, 886, 64, 64};
// Texture pattern keys from LMenuDeviceBtn_Type, in the original texture-table order.
inline constexpr std::array<std::string_view, 18> icons{
    "DeviceIconBestFriend^x", "DeviceIconBook^x", "DeviceIconBook2^x", "DeviceIconCatalogue^x",
    "DeviceIconChatLog^y", "DeviceIconClientList^w", "DeviceIconLicense^x", "DeviceIconMap^x",
    "DeviceIconMile^x", "DeviceIconMyDesign^x", "DeviceIconPhoto^x", "DeviceIconProfile^x",
    "DeviceIconRecipe^x", "DeviceIconRecipePlus^w", "DeviceIconRescue^x", "DeviceIconShare^x",
    "DeviceIconStudy^w", "DeviceIconTips^w"};

inline constexpr std::array<std::string_view, 15> wipe_icons{
    "DeviceIconBook2^w", "DeviceIconBook^w", "DeviceIconCatalogue^w", "DeviceIconChatLog^w",
    "DeviceIconClientList^q", "DeviceIconMap^w", "DeviceIconMile^w", "DeviceIconMyDesign^w",
    "DeviceIconProfile^w", "DeviceIconRecipePlus^w", "DeviceIconRecipe^w", "DeviceIconStudy^q",
    "DeviceIconTips^w", "DeviceIconClientList^w", "DeviceIconStudy^w"};
inline constexpr std::array<std::string_view, 3> wipe_effects{
    "RingMenuSignsEf_01^s", "RingMenuSignsEf_02^s", "RingMenuSignsEf_03^s"};
inline constexpr Cell wipe_solid{588, 940, 1, 1};

constexpr Cell wipe_icon(unsigned index) {
    return {588 + index % 8 * 182, 566 + index / 8 * 184, 180, 180};
}

constexpr Cell wipe_effect(unsigned index) {
    return {602 + index * 82, 938, 80, 80};
}

constexpr Cell icon(unsigned index) {
    return {588 + index % 7 * 188, index / 7 * 188, 180, 180};
}

constexpr std::array<float, 4> uv(Cell cell) {
    return {float(cell.x) / width, float(cell.y) / height,
            float(cell.x + cell.width) / width, float(cell.y + cell.height) / height};
}
}
