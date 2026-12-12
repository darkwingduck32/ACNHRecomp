#pragma once

#include "bell_number_raster.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace native_scene {

inline Texture load_bell_atlas(const std::filesystem::path& romfs) {
    Texture atlas{bell_atlas_width, bell_atlas_height, std::vector<uint8_t>(bell_atlas_width * bell_atlas_height * 4), false, true};
    raster_bell_numbers(atlas, romfs);
    const GameLayout layout(romfs, "LBellCounterRT");
    auto frame = layout.art("W_BaseL_00", GameLayoutArt::bell);
    auto stripe = layout.art("W_BaseStripe_00", GameLayoutArt::bell);
    auto icon_base = layout.art("P_IconBase_00", GameLayoutArt::bell);
    auto icon = layout.art("P_Icon_00", GameLayoutArt::bell);
    // Source panes use an authored three-degree clockwise rotation in layout
    // space. Apply it to the art tiles so the normal sprite ABI stays unchanged.
    constexpr float cosine = .998629535f, sine = .052335956f;
    auto layer = [&](const Texture& texture, int dst_x, int dst_width, int dst_height, bool is_cap) {
        const float width = is_cap ? 262.f : 96.f;
        const auto height = static_cast<int>(texture.height);
        for (int y = 0; y < dst_height; ++y)
            for (int x = 0; x < dst_width; ++x) {
                const float dx = x + .5f - dst_width / 2.f, dy = y + .5f - dst_height / 2.f;
                const int sx = static_cast<int>(std::floor(cosine * dx + sine * dy + width / 2));
                const int sy = static_cast<int>(std::floor(cosine * dy - sine * dx + height / 2.f));
                if (sx < 0 || sx >= width || sy < 0 || sy >= height) continue;
                const int u = is_cap ? std::min({sx, int(width) - 1 - sx, 127}) : sx;
                const auto* source = texture.rgba.data() + (size_t(sy) * texture.width + u) * 4;
                auto* dest = atlas.rgba.data() + (size_t(y) * atlas.width + dst_x + x) * 4;
                const unsigned keep = dest[3] * (255 - source[3]), alpha = source[3] * 255u + keep;
                if (!alpha) continue;
                for (size_t c = 0; c < 3; ++c)
                    dest[c] = static_cast<uint8_t>((source[c] * source[3] * 255u + dest[c] * keep + alpha / 2) / alpha);
                dest[3] = static_cast<uint8_t>((alpha + 127) / 255);
            }
    };
    layer(frame, 0, 272, 144, true);
    layer(stripe, 0, 272, 144, true);
    layer(icon_base, 288, 104, 104, false);
    layer(icon, 288, 104, 104, false);
    return atlas;
}

}  // namespace native_scene
