#pragma once

#include "camera_guide_atlas.h"
#include "clock_runtime_atlas.h"

namespace native_scene {

inline Texture load_camera_guide_atlas(const std::filesystem::path& romfs) {
    auto result = read_camera_guide_atlas(romfs);
    clock_detail::LayoutFont font;
    font.open(read_button_guide_font(romfs), L"ParkExt");
    font.set_size(40);
    for (unsigned i = 0; i < camera_guide_atlas::buttons.size(); ++i) {
        const auto code = camera_guide_atlas::buttons[i];
        const auto cell = camera_guide_atlas::button(i);
        // The taller right-stick glyph fits the cell at 38 pixels.
        if (code == u'\ue105') font.set_size(38);
        clock_detail::GlyphMask glyph{};
        try {
            glyph = font.glyph(code, true);
        } catch (const std::runtime_error&) {
            continue;
        }
        if (glyph.alpha.empty()) continue;
        const auto center_x = (double(cell.width) - glyph.width) / 2;
        const auto center_y = (double(cell.height) - glyph.height) / 2;
        for (unsigned y = cell.y; y < cell.y + cell.height; ++y)
            for (unsigned x = cell.x; x < cell.x + cell.width; ++x)
                std::fill_n(result.rgba.begin() + (size_t(y) * result.width + x) * 4, 3, uint8_t{255});
        clock_detail::paint(result, {uint16_t(cell.x), uint16_t(cell.y), uint16_t(cell.width), uint16_t(cell.height)},
            [&](int x, int y) {
                return clock_detail::sample(x - center_x, y - center_y,
                    [&](int x, int y) { return clock_detail::glyph_pixel(glyph, x, y); });
            });
    }
    return result;
}

}  // namespace native_scene
