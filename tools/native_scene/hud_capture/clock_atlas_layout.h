#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace native_scene::clock_atlas {

inline constexpr unsigned width = 512;
inline constexpr unsigned height = 1024;

struct Rect {
    uint16_t x, y, width, height;
};

struct Glyph {
    uint32_t character;
    Rect cell;
};

struct Weekday {
    std::string_view label;
    float logical_width;
    Rect cell;
};

// Keep the established US English cells so the same typed UVs work with
// either the legacy atlas or the runtime masks from the authored Seurat font.
inline constexpr auto small_glyphs = std::to_array<Glyph>({
    {'.', {1, 1, 8, 8}},
    {'0', {11, 1, 27, 40}},
    {'1', {40, 1, 15, 40}},
    {'2', {57, 1, 27, 40}},
    {'3', {86, 1, 27, 41}},
    {'4', {115, 1, 29, 40}},
    {'5', {146, 1, 27, 39}},
    {'6', {175, 1, 27, 41}},
    {'7', {204, 1, 25, 39}},
    {'8', {231, 1, 28, 41}},
    {'9', {261, 1, 27, 41}},
    {'A', {290, 1, 39, 40}},
    {'D', {331, 1, 34, 38}},
    {'F', {367, 1, 27, 39}},
    {'J', {396, 1, 27, 40}},
    {'M', {425, 1, 38, 40}},
    {'N', {465, 1, 31, 40}},
    {'O', {1, 44, 38, 41}},
    {'P', {41, 44, 31, 39}},
    {'S', {74, 44, 32, 41}},
    {'T', {108, 44, 31, 39}},
    {'W', {141, 44, 46, 40}},
    {'a', {189, 44, 27, 31}},
    {'b', {218, 44, 28, 40}},
    {'c', {248, 44, 27, 31}},
    {'d', {277, 44, 28, 40}},
    {'e', {307, 44, 28, 31}},
    {'g', {337, 44, 28, 38}},
    {'h', {367, 44, 26, 40}},
    {'i', {395, 44, 8, 40}},
    {'l', {405, 44, 7, 40}},
    {'m', {414, 44, 38, 31}},
    {'n', {454, 44, 26, 31}},
    {'o', {1, 87, 30, 32}},
    {'p', {33, 87, 28, 38}},
    {'r', {63, 87, 17, 31}},
    {'s', {82, 87, 25, 31}},
    {'t', {109, 87, 18, 39}},
    {'u', {129, 87, 25, 30}},
    {'v', {156, 87, 27, 31}},
    {'y', {185, 87, 27, 38}},
});

inline constexpr auto large_glyphs = std::to_array<Glyph>({
    {'0', {214, 87, 54, 79}},
    {'1', {270, 87, 29, 77}},
    {'2', {301, 87, 53, 77}},
    {'3', {356, 87, 52, 79}},
    {'4', {410, 87, 57, 77}},
    {'5', {1, 168, 52, 77}},
    {'6', {55, 168, 53, 79}},
    {'7', {110, 168, 51, 77}},
    {'8', {163, 168, 55, 79}},
    {'9', {220, 168, 53, 79}},
    {':', {275, 168, 15, 57}},
});

inline constexpr Rect colon{292, 168, 40, 40};
inline constexpr Rect colon_lower{334, 168, 40, 40};
inline constexpr Rect line{376, 168, 6, 7};
inline constexpr Rect line_center{392, 168, 4, 7};
inline constexpr Rect line_right{384, 168, 6, 7};

inline constexpr auto weekday_masks = std::to_array<Weekday>({
    {"Mon.", 141.25f, {1, 249, 282, 120}},
    {"Tue.", 130.f, {1, 371, 260, 120}},
    {"Wed.", 142.7265625f, {1, 493, 285, 120}},
    {"Thu.", 130.f, {1, 615, 260, 120}},
    {"Fri.", 107.5f, {263, 615, 215, 120}},
    {"Sat.", 121.75f, {1, 737, 244, 120}},
    {"Sun.", 132.25f, {247, 737, 264, 120}},
});

inline constexpr std::array<float, 4> uv(Rect cell, unsigned horizontal_inset = 0) {
    return {float(cell.x + horizontal_inset) / width, float(cell.y) / height,
            float(cell.x + cell.width - horizontal_inset) / width,
            float(cell.y + cell.height) / height};
}

}  // namespace native_scene::clock_atlas
