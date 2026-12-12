#pragma once

#include "clock_atlas_layout.h"
#include "../game_asset.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace native_scene {
namespace clock_detail {

struct GlyphMask {
    int width, height, left, top, advance;
    std::vector<uint8_t> alpha;
};

class LayoutFont {
public:
    LayoutFont() = default;
    LayoutFont(const LayoutFont&) = delete;
    LayoutFont& operator=(const LayoutFont&) = delete;

    ~LayoutFont() {
        if (original_ && original_ != HGDI_ERROR) SelectObject(dc_, original_);
        if (font_) DeleteObject(font_);
        if (dc_) DeleteDC(dc_);
        if (memory_) RemoveFontMemResourceEx(memory_);
    }

    void open(std::vector<uint8_t> font, const wchar_t* family) {
        DWORD count{};
        memory_ = AddFontMemResourceEx(font.data(), static_cast<DWORD>(font.size()), nullptr, &count);
        dc_ = CreateCompatibleDC(nullptr);
        family_ = family;
        if (!memory_ || !count || !dc_)
            throw std::runtime_error("could not load the authored layout font");
    }

    void set_size(int size) {
        const auto font = CreateFontW(-size, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                      DEFAULT_CHARSET, OUT_TT_ONLY_PRECIS, CLIP_DEFAULT_PRECIS,
                                      ANTIALIASED_QUALITY, DEFAULT_PITCH, family_);
        if (!font) throw std::runtime_error("could not create the layout font context");
        const auto previous = SelectObject(dc_, font);
        if (!previous || previous == HGDI_ERROR) {
            DeleteObject(font);
            throw std::runtime_error("could not select the authored layout font");
        }
        if (font_) DeleteObject(font_);
        else original_ = previous;
        font_ = font;
        std::array<wchar_t, LF_FACESIZE> selected{};
        if (!GetTextFaceW(dc_, static_cast<int>(selected.size()), selected.data()) ||
            std::wstring_view(selected.data()) != family_)
            throw std::runtime_error("could not select the authored layout font family");
    }

    int ascent_minus_descent(int pixels) const {
        // The clock positions its badge text using the face's horizontal
        // metrics. The GDI bitmap metrics use the larger Windows line box.
        std::array<uint8_t, 4> vertical{};
        std::array<uint8_t, 2> em{};
        constexpr DWORD hhea = 0x61656868, head = 0x64616568;
        if (GetFontData(dc_, hhea, 4, vertical.data(), DWORD(vertical.size())) != vertical.size() ||
            GetFontData(dc_, head, 18, em.data(), DWORD(em.size())) != em.size())
            throw std::runtime_error("missing authored clock font metrics");
        const int ascent = int(uint16_t(vertical[0]) << 8 | vertical[1]);
        const int descent = -int(int16_t(uint16_t(vertical[2]) << 8 | vertical[3]));
        const int units = int(uint16_t(em[0]) << 8 | em[1]);
        if (!units || ascent > units * 2 || descent < 0 || descent > units)
            throw std::invalid_argument("invalid authored clock font metrics");
        return (ascent * pixels + units - 1) / units - (descent * pixels + units - 1) / units;
    }

    GlyphMask glyph(uint32_t character, bool allow_empty = false) const {
        constexpr MAT2 identity{{0, 1}, {0, 0}, {0, 0}, {0, 1}};
        GLYPHMETRICS metrics{};
        const DWORD length = GetGlyphOutlineW(dc_, character, GGO_GRAY8_BITMAP, &metrics, 0, nullptr, &identity);
        if (!length && allow_empty) return {};
        const auto stride = (metrics.gmBlackBoxX + 3u) & ~3u;
        if (!length || length == GDI_ERROR || metrics.gmBlackBoxX > 128 || metrics.gmBlackBoxY > 128 ||
            length != stride * metrics.gmBlackBoxY)
            throw std::runtime_error("invalid glyph mask in authored clock font");
        std::vector<uint8_t> coverage(length);
        if (GetGlyphOutlineW(dc_, character, GGO_GRAY8_BITMAP, &metrics, length, coverage.data(), &identity) != length)
            throw std::runtime_error("could not rasterize an authored clock glyph");
        const int width = static_cast<int>(metrics.gmBlackBoxX), height = static_cast<int>(metrics.gmBlackBoxY);
        GlyphMask glyph{width, height, int(metrics.gmptGlyphOrigin.x), -int(metrics.gmptGlyphOrigin.y), metrics.gmCellIncX,
                        std::vector<uint8_t>(size_t(width) * height)};
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
                glyph.alpha[size_t(y) * width + x] =
                    static_cast<uint8_t>((std::min<uint32_t>(coverage[y * stride + x], 64) * 255 + 32) / 64);
        return glyph;
    }

private:
    HANDLE memory_{};
    HDC dc_{};
    HFONT font_{};
    HGDIOBJ original_{};
    const wchar_t* family_{};
};

using clock_atlas::Rect;

template<class Pixel> uint8_t sample(double x, double y, const Pixel& pixel) {
    const auto left = static_cast<int>(std::floor(x)), top = static_cast<int>(std::floor(y));
    const auto fx = x - left, fy = y - top;
    const auto upper = std::lerp(double(pixel(left, top)), double(pixel(left + 1, top)), fx);
    const auto lower = std::lerp(double(pixel(left, top + 1)), double(pixel(left + 1, top + 1)), fx);
    return static_cast<uint8_t>(std::lround(std::lerp(upper, lower, fy)));
}

inline uint8_t sample_mask(const Texture& source, double x, double y) {
    return sample(x, y, [&](int col, int row) {
        const auto u = std::clamp(col, 0, int(source.width) - 1);
        const auto v = std::clamp(row, 0, int(source.height) - 1);
        return source.rgba[(size_t(v) * source.width + u) * 4 + 3];
    });
}

template<class Pixel> void paint(Texture& atlas, const Rect& cell, const Pixel& pixel) {
    if (!cell.width || !cell.height || cell.x + cell.width > atlas.width || cell.y + cell.height > atlas.height)
        throw std::invalid_argument("clock artwork falls outside its atlas");
    for (int y = 0; y < cell.height; ++y)
        for (int x = 0; x < cell.width; ++x)
            atlas.rgba[(size_t(cell.y + y) * atlas.width + cell.x + x) * 4 + 3] = pixel(x, y);
}

inline uint8_t glyph_pixel(const GlyphMask& glyph, int x, int y) {
    if (x < 0 || y < 0 || x >= glyph.width || y >= glyph.height) return 0;
    return glyph.alpha[size_t(y) * glyph.width + x];
}

inline void paint_glyph(Texture& atlas, const Rect& cell, const GlyphMask& glyph, bool strict_extent = true) {
    int left = glyph.width, right = 0, top = glyph.height, bottom = 0;
    for (int y = 0; y < glyph.height; ++y)
        for (int x = 0; x < glyph.width; ++x) {
            if (!glyph_pixel(glyph, x, y)) continue;
            left = std::min(left, x);
            right = std::max(right, x + 1);
            top = std::min(top, y);
            bottom = std::max(bottom, y + 1);
        }
    if (!strict_extent && (left >= right || top >= bottom)) return;
    if (left >= right || top >= bottom || (strict_extent && (std::abs(right - left - int(cell.width)) > 5 ||
        std::abs(bottom - top - int(cell.height)) > 5)))
        throw std::invalid_argument("clock glyph coverage differs from the US English atlas cell");

    // Use the established ink extent so both the typed glyph box and the UV
    // stay valid when the platform rasterizer rounds a hinted edge differently.
    paint(atlas, cell, [&](int x, int y) {
        return sample(left + (x + .5) * (right - left) / cell.width - .5,
                      top + (y + .5) * (bottom - top) / cell.height - .5,
                      [&](int col, int row) { return glyph_pixel(glyph, col, row); });
    });
}

inline void paint_colon(Texture& atlas, const Rect& cell, const Texture& source, bool rotated) {
    // The two authored panes use a centered 1.7 UV scale and a quarter-turn
    // for the lower dot. The legacy 40-pixel cells retain the subpixel edges.
    constexpr double scale = 1.7;
    paint(atlas, cell, [&](int x, int y) {
        auto dx = ((x + .5) / cell.width - .5) * source.width * scale;
        auto dy = ((y + .5) / cell.height - .5) * source.height * scale;
        if (rotated) {
            const auto before = dx;
            dx = dy;
            dy = -before;
        }
        return sample_mask(source, source.width / 2. + dx - .5, source.height / 2. + dy - .5);
    });
}

inline void paint_weekday(Texture& atlas, const clock_atlas::Weekday& row, const Texture& cap, const LayoutFont& font,
                          int ascent_minus_descent) {
    const auto& cell = row.cell;
    constexpr double pixel_ratio = 2, text_scale = 1.5;
    if (cell.height != 120 || cell.width < 4 * cap.width)
        throw std::invalid_argument("unsupported clock weekday badge bounds");
    std::vector<GlyphMask> glyphs;
    glyphs.reserve(row.label.size());
    for (unsigned char character : row.label) glyphs.push_back(font.glyph(character));
    const auto cap_width = int(cap.width) * 2;
    const auto crop_y = (int(cap.height) * 2 - cell.height) / 2;
    const double baseline = (27 + ascent_minus_descent * .375) * pixel_ratio;
    const double label_left = (cell.width - (row.logical_width - cap.width) * pixel_ratio) / 2 + 4;

    paint(atlas, cell, [&](int x, int y) {
        const int cap_x = std::min({x, int(cell.width) - 1 - x, cap_width - 1});
        const auto background = sample_mask(cap, (cap_x + .5) / pixel_ratio - .5,
                                            (y + crop_y + .5) / pixel_ratio - .5);
        double pen = label_left;
        uint8_t ink = 0;
        for (const auto& glyph : glyphs) {
            const auto local_x = (x + .5 - pen) / text_scale - glyph.left - .5;
            const auto local_y = (y + .5 - baseline) / text_scale - glyph.top - .5;
            ink = std::max(ink, sample(local_x, local_y, [&](int col, int scan) {
                return glyph_pixel(glyph, col, scan);
            }));
            pen += glyph.advance * text_scale;
        }
        return static_cast<uint8_t>(unsigned(background) * (255 - ink) / 255);
    });
}

}  // namespace clock_detail

inline Texture load_clock_atlas(const std::filesystem::path& romfs) {
    using namespace clock_atlas;
    using namespace clock_detail;
    Texture atlas{width, height, std::vector<uint8_t>(size_t(width) * height * 4, 255), false, true};
    for (size_t i = 3; i < atlas.rgba.size(); i += 4) atlas.rgba[i] = 0;
    const GameLayout layout(romfs, "LClock");
    const auto top = layout.art("P_Colon_00", GameLayoutArt::clock_mask);
    const auto bottom = layout.art("P_Colon_01", GameLayoutArt::clock_mask);
    const auto rule = layout.art("W_Line_00", GameLayoutArt::clock_mask);
    const auto badge = layout.art("W_WeekBase_00_USenEUen", GameLayoutArt::clock_mask);
    paint_colon(atlas, colon, top, false);
    paint_colon(atlas, colon_lower, bottom, true);
    paint(atlas, line, [&](int x, int y) { return sample_mask(rule, x, y); });
    paint(atlas, line_right, [&](int x, int y) { return sample_mask(rule, rule.width - 1 - x, y); });
    paint(atlas, line_center, [&](int, int y) { return sample_mask(rule, rule.width - 1, y); });

    LayoutFont font;
    font.open(read_bell_number_font(romfs), L"nintendoP_Seurat-B_003");
    font.set_size(96);
    for (const auto& glyph : large_glyphs) paint_glyph(atlas, glyph.cell, font.glyph(glyph.character));
    font.set_size(48);
    for (const auto& glyph : small_glyphs) paint_glyph(atlas, glyph.cell, font.glyph(glyph.character));
    const auto badge_metrics = font.ascent_minus_descent(48);
    for (const auto& day : weekday_masks) paint_weekday(atlas, day, badge, font, badge_metrics);
    return atlas;
}

}  // namespace native_scene
