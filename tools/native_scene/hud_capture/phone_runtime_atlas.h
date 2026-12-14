#pragma once

#include "clock_runtime_atlas.h"
#include "phone_atlas_layout.h"

namespace native_scene {

inline Texture load_nook_phone_atlas(const std::filesystem::path& romfs) {
    using namespace phone_atlas;
    const auto artwork = read_nook_phone_artwork(romfs, icons);
    Texture atlas{width, height, std::vector<uint8_t>(size_t(width) * height * 4), false, true};
    const auto paint = [&](Cell cell, const Texture& source, bool mirror_vertical = false) {
        for (unsigned y = 0; y < cell.height; ++y) {
            float v = (float(y) + .5f) / cell.height;
            if (mirror_vertical) v = 1.f - std::abs(2.f * v - 1.f);
            for (unsigned x = 0; x < cell.width; ++x) {
                const float u = (float(x) + .5f) / cell.width;
                for (size_t channel = 0; channel < 4; ++channel) {
                    atlas.rgba[(size_t(cell.y + y) * width + cell.x + x) * 4 + channel] = clock_detail::sample(
                        u * source.width - .5, v * source.height - .5, [&](int px, int py) {
                            const auto col = std::clamp(px, 0, int(source.width) - 1);
                            const auto row = std::clamp(py, 0, int(source.height) - 1);
                            return source.rgba[(size_t(row) * source.width + col) * 4 + channel];
                        });
                }
            }
        }
    };
    const auto notification = [&](Cell cell, std::array<uint8_t, 3> tint) {
        const auto& badge = artwork.badge;
        if (badge.width != cell.width / 2 || badge.height != cell.height / 2)
            throw std::invalid_argument("invalid authored phone badge dimensions");
        constexpr std::array<uint8_t, 3> border{234, 227, 199};
        for (unsigned y = 0; y < cell.height; ++y) {
            for (unsigned x = 0; x < cell.width; ++x) {
                const auto in_x = std::min(x, cell.width - 1 - x);
                const auto in_y = std::min(y, cell.height - 1 - y);
                const auto* source = &badge.rgba[(size_t(in_y) * badge.width + in_x) * 4];
                auto* destination = &atlas.rgba[(size_t(cell.y + y) * width + cell.x + x) * 4];
                for (size_t channel = 0; channel < 3; ++channel) {
                    const float linear = std::lerp(float(border[channel]), float(tint[channel]), source[0] / 255.f) / 255.f;
                    const float display = linear <= .0031308f ? 12.92f * linear : 1.055f * std::pow(linear, 1.f / 2.4f) - .055f;
                    destination[channel] = uint8_t(std::lround(display * 255.f));
                }
                destination[3] = source[3];
            }
        }
    };
    paint(shell, artwork.shell, true);
    paint(tile, artwork.app_base);
    paint(cursor, artwork.cursor);
    paint(signal, artwork.signal);
    paint(battery, artwork.battery);
    paint(dot, artwork.dot);
    paint(page_selection, artwork.dot);
    for (unsigned y = 0; y < page_selection.height; ++y) {
        for (unsigned x = 0; x < page_selection.width; ++x) {
            const double inner_x = (double(x) + .5 - page_selection.width * .5) * 1.9 + artwork.dot.width * .5 - .5;
            const double inner_y = (double(y) + .5 - page_selection.height * .5) * 1.9 + artwork.dot.height * .5 - .5;
            const auto hole = clock_detail::sample_mask(artwork.dot, inner_x, inner_y);
            auto& alpha = atlas.rgba[(size_t(page_selection.y + y) * width + page_selection.x + x) * 4 + 3];
            alpha = uint8_t((unsigned(alpha) * (255 - hole) + 127) / 255);
        }
    }
    notification(unread, {255, 24, 18});
    notification(notice, {25, 151, 136});
    for (unsigned index = 0; index < icons.size(); ++index) paint(icon(index), artwork.icons[index]);
    paint_nook_phone_wipe_artwork(romfs, atlas);
    return atlas;
}

}
