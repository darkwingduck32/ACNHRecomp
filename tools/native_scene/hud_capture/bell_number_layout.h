#pragma once

#include <array>
#include <cstddef>

namespace native_scene {

// SystemB uses a 48-pixel design size. These layout-space glyph bounds
// include its bearings at the 72-pixel atlas raster scale.
struct BellNumberGlyph {
    char16_t character;
    int width, top, height;
};
inline constexpr std::array<BellNumberGlyph, 11> bell_number_glyphs{{
    {u'0', 47, -57, 59}, {u'1', 47, -57, 58}, {u'2', 47, -58, 58}, {u'3', 47, -57, 59},
    {u'4', 47, -57, 58}, {u'5', 47, -56, 58}, {u'6', 47, -57, 59}, {u'7', 47, -56, 57},
    {u'8', 47, -57, 59}, {u'9', 47, -57, 59}, {u',', 23, -12, 18},
}};
inline constexpr unsigned bell_atlas_width = 512, bell_atlas_height = 384;

inline constexpr std::array<int, 2> bell_glyph_cell(std::size_t index) {
    return {static_cast<int>(index % 8) * 62 + 2, 222 + static_cast<int>(index / 8) * 82};
}

}  // namespace native_scene
