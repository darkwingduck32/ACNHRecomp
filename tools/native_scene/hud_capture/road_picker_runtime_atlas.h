#pragma once

#include "clock_runtime_atlas.h"
#include "road_picker_atlas_layout.h"

namespace native_scene {

inline Texture load_road_picker_atlas(const std::filesystem::path& romfs) {
    using namespace road_picker_atlas;
    const auto art = read_road_picker_artwork(romfs);
    Texture atlas{width, height, std::vector<uint8_t>(size_t(width) * height * 4), false, true};
    const auto mirror = [](double x) { return 1. - std::abs(2. * x - 1.); };
    const auto component = [](const Texture& texture, double u, double v, size_t channel) {
        return clock_detail::sample(u * texture.width - .5, v * texture.height - .5, [&](int x, int y) {
            const auto col = std::clamp(x, 0, int(texture.width) - 1);
            const auto row = std::clamp(y, 0, int(texture.height) - 1);
            return texture.rgba[(size_t(row) * texture.width + col) * 4 + channel];
        });
    };
    const auto display = [](double linear) {
        const double value = linear <= .0031308 ? 12.92 * linear : 1.055 * std::pow(linear, 1. / 2.4) - .055;
        return uint8_t(std::lround(std::clamp(value, 0., 1.) * 255));
    };
    const auto display_tint = [&](std::array<uint8_t, 3> linear) {
        std::array<uint8_t, 4> rgba{0, 0, 0, 255};
        for (size_t c = 0; c < 3; ++c) rgba[c] = display(linear[c] / 255.);
        return rgba;
    };
    std::array<double, 256> linear_channels{};
    for (size_t i = 0; i < linear_channels.size(); ++i) {
        const double value = i / 255.;
        linear_channels[i] = value <= .04045 ? value / 12.92 : std::pow((value + .055) / 1.055, 2.4);
    }
    const auto overlay = [&](auto base, const Texture& image, double u, double v) {
        if (u < 0. || u > 1. || v < 0. || v > 1.) return base;
        const double alpha = component(image, u, v, 3) / 255.;
        for (size_t c = 0; c < 3; ++c)
            base[c] = display(std::lerp(linear_channels[base[c]], linear_channels[component(image, u, v, c)], alpha));
        return base;
    };
    const auto paint = [&](Cell cell, const auto& pixel) {
        for (unsigned y = 0; y < cell.height; ++y)
            for (unsigned x = 0; x < cell.width; ++x) {
                const auto rgba = pixel((x + .5) / cell.width, (y + .5) / cell.height);
                std::ranges::copy(rgba, atlas.rgba.begin() + ((size_t(cell.y) + y) * width + cell.x + x) * 4);
            }
    };
    // The sprite attachment takes display-encoded RGB. The layout tints and
    // RGB565 ramps are authored in linear light, while the ASTC icons are sRGB.
    const auto paper = display_tint({255, 241, 195});
    paint(panel, [&](double u, double v) {
        auto rgba = paper;
        rgba[3] = component(art.panel, mirror(u), v, 3);
        return rgba;
    });
    const auto dot = [&](Cell cell, std::array<uint8_t, 3> tint) {
        const auto color = display_tint(tint);
        paint(cell, [&](double u, double v) {
            auto rgba = color;
            rgba[3] = component(art.locked_dot, u, v, 3);
            return rgba;
        });
    };
    // The normal and selected material colors are the endpoints of LRoadSelectBtn_Select.
    dot(locked, {217, 192, 149});
    dot(locked_focused, {0, 119, 101});
    paint(cursor, [&](double u, double v) {
        return std::array<uint8_t, 4>{component(art.cursor, u, v, 0), component(art.cursor, u, v, 1),
                                      component(art.cursor, u, v, 2), component(art.cursor, u, v, 3)};
    });
    const auto paint_mask = [&](Cell cell, const Texture& mask, bool flip = false, bool mirrored = false) {
        paint(cell, [&](double u, double v) {
            const auto x = mirrored ? mirror(u) : flip ? 1. - u : u;
            return std::array<uint8_t, 4>{255, 255, 255, component(mask, x, v, 3)};
        });
    };
    paint_mask(label_cap, art.label_cap);
    paint_mask(label_cap_right, art.label_cap, true);
    paint_mask(label_beak, art.label_beak, false, true);
    paint_mask(guide_cap, art.guide_cap);
    paint_mask(guide_cap_right, art.guide_cap, true);
    // The three guide quads meet at the flat edge of the cap. Preserve coverage when
    // the sprite sampler straddles the atlas cell boundary at those joins.
    for (unsigned y = 0; y < guide_cap.height; ++y) {
        const auto left = (size_t(guide_cap.y + y) * width + guide_cap.x + guide_cap.width - 1) * 4;
        const auto right = (size_t(guide_cap_right.y + y) * width + guide_cap_right.x) * 4;
        std::copy_n(atlas.rgba.begin() + left, 4, atlas.rgba.begin() + left + 4);
        std::copy_n(atlas.rgba.begin() + right, 4, atlas.rgba.begin() + right - 4);
    }
    clock_detail::LayoutFont button_font;
    button_font.open(read_button_guide_font(romfs), L"ParkExt");
    button_font.set_size(40);
    for (size_t i = 0; i < guide_icons.size(); ++i) {
        const auto glyph = button_font.glyph(uint32_t(first_guide_icon + i));
        paint(guide_icons[i], [&](double u, double v) {
            const auto coverage = clock_detail::sample(u * glyph.width - .5, v * glyph.height - .5,
                [&](int x, int y) { return clock_detail::glyph_pixel(glyph, x, y); });
            return std::array<uint8_t, 4>{255, 255, 255, coverage};
        });
    }
    const auto custom_design = display_tint({239, 99, 114});
    const std::array permit_tints{display_tint({8, 92, 229}), display_tint({180, 70, 7})};
    const auto permit_mask = [&](double u, double v) {
        if (u < 0. || u > 1. || v < 0. || v > 1.) return uint8_t{0};
        return component(art.permit_base, mirror(u), v, 3);
    };
    for (size_t i = 0; i < controls; ++i) {
        const auto& icon = art.icons[i];
        const auto bands = i < 2 ? season_bands : 1;
        for (size_t band = 0; band < bands; ++band) {
            paint(option(i, band), [&](double u, double v) {
                std::array<uint8_t, 4> rgba{};
                if (i < 2) {
                    // RoadGrassColor reads Ocl, Grd and AlbGry in that slot order.
                    const auto occlusion = component(art.occlusion[i], u, v, 0) / 255.;
                    const auto grade_position = linear_channels[component(icon, u, v, 0)];
                    const auto row = double(band) / (season_bands - 1);
                    for (size_t c = 0; c < 3; ++c) {
                        const auto tint = component(art.gradients[i], grade_position, row, c);
                        rgba[c] = display(occlusion * tint / 255.);
                    }
                    rgba[3] = component(icon, u, v, 3);
                } else if (i >= 10) {
                    const auto coverage = permit_mask(u, v);
                    const double stripe = permit_mask(.5 + (u - .5) * 1.1, .5 + (v - .5) * 1.12) / 255.;
                    for (size_t c = 0; c < 3; ++c)
                        rgba[c] = display(std::lerp(linear_channels[paper[c]],
                                                    linear_channels[permit_tints[i - 10][c]], stripe));
                    rgba[3] = coverage;
                    // W_BaseL surrounds its stripe. Each 128-unit icon has a .9-scaled part.
                    rgba = overlay(rgba, icon, .5 + (u - .5) * 1.8, .5 + (v - .5) * 1.5);
                } else if (i == 9) {
                    // The 180-unit picture uses the .6 scale in LRoadTex, on a 170-unit tile.
                    constexpr double scale = 170. / (180. * .6);
                    rgba = overlay(custom_design, icon, .5 + (u - .5) * scale, .5 + (v - .5) * scale);
                } else {
                    for (size_t c = 0; c < 4; ++c)
                        rgba[c] = component(icon, .5 + (u - .5) / 1.2, .5 + (v - .5) / 1.2, c);
                }
                if (i < 10)
                    rgba[3] = uint8_t((unsigned(rgba[3]) * component(art.tile_mask, mirror(u), mirror(v), 3) + 127) / 255);
                return rgba;
            });
        }
    }
    return atlas;
}

}  // namespace native_scene
