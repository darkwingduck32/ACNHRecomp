#pragma once

#include "bell_number_layout.h"
#include "../game_asset.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <array>
#include <stdexcept>
#include <string_view>

namespace native_scene {

inline void raster_bell_numbers(Texture& atlas, const std::filesystem::path& romfs) {
    if (atlas.width != bell_atlas_width || atlas.height != bell_atlas_height ||
        atlas.rgba.size() != bell_atlas_width * bell_atlas_height * 4)
        throw std::invalid_argument("invalid Bells number atlas dimensions");
    auto data = read_bell_number_font(romfs);
    struct FontResources {
        HANDLE memory{};
        HDC dc{};
        HFONT font{};
        HGDIOBJ previous{};
        ~FontResources() {
            if (previous && previous != HGDI_ERROR) SelectObject(dc, previous);
            if (font) DeleteObject(font);
            if (dc) DeleteDC(dc);
            if (memory) RemoveFontMemResourceEx(memory);
        }
    } resources;
    DWORD count{};
    resources.memory = AddFontMemResourceEx(data.data(), static_cast<DWORD>(data.size()), nullptr, &count);
    if (!resources.memory || !count)
        throw std::runtime_error("could not load the authored Bells font");
    resources.dc = CreateCompatibleDC(nullptr);
    constexpr wchar_t family[] = L"nintendoP_Seurat-B_003";
    resources.font = CreateFontW(-72, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                 DEFAULT_CHARSET, OUT_TT_ONLY_PRECIS, CLIP_DEFAULT_PRECIS,
                                 ANTIALIASED_QUALITY, DEFAULT_PITCH, family);
    if (!resources.dc || !resources.font)
        throw std::runtime_error("could not create the Bells font context");
    resources.previous = SelectObject(resources.dc, resources.font);
    std::array<wchar_t, LF_FACESIZE> face{};
    if (!resources.previous || resources.previous == HGDI_ERROR ||
        !GetTextFaceW(resources.dc, static_cast<int>(face.size()), face.data()) ||
        std::wstring_view(face.data()) != family)
        throw std::runtime_error("could not select the authored Bells font");

    constexpr MAT2 identity{{0, 1}, {0, 0}, {0, 0}, {0, 1}};
    // The pane's linear {255, 241, 195} material is displayed in sRGB.
    constexpr std::array<uint8_t, 3> color{255, 249, 227};
    for (size_t i = 0; i < bell_number_glyphs.size(); ++i) {
        const auto& glyph = bell_number_glyphs[i];
        GLYPHMETRICS metrics{};
        const DWORD length = GetGlyphOutlineW(resources.dc, glyph.character, GGO_GRAY8_BITMAP,
                                              &metrics, 0, nullptr, &identity);
        const unsigned stride = (metrics.gmBlackBoxX + 3u) & ~3u;
        if (!length || length == GDI_ERROR || metrics.gmBlackBoxX > 62 || metrics.gmBlackBoxY > 82 ||
            length != stride * metrics.gmBlackBoxY)
            throw std::runtime_error("invalid glyph mask in authored Bells font");
        std::vector<uint8_t> coverage(length);
        if (GetGlyphOutlineW(resources.dc, glyph.character, GGO_GRAY8_BITMAP,
                             &metrics, length, coverage.data(), &identity) != length)
            throw std::runtime_error("could not rasterize an authored Bells digit");

        const auto [cell_x, cell_y] = bell_glyph_cell(i);
        const auto origin = metrics.gmptGlyphOrigin;
        for (unsigned y = 0; y < metrics.gmBlackBoxY; ++y) {
            const int row = static_cast<int>(y) - origin.y - glyph.top;
            if (row < 0 || row >= glyph.height) continue;
            for (unsigned x = 0; x < metrics.gmBlackBoxX; ++x) {
                const int column = static_cast<int>(x) + origin.x;
                if (column < 0 || column >= glyph.width) continue;
                auto* rgba = atlas.rgba.data() + (size_t(cell_y + row) * atlas.width + cell_x + column) * 4;
                std::ranges::copy(color, rgba);
                rgba[3] = static_cast<uint8_t>((std::min<uint32_t>(coverage[y * stride + x], 64) * 255 + 32) / 64);
            }
        }
    }
}

}  // namespace native_scene
