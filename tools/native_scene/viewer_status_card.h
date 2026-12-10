#pragma once

#include "snapshot.h"
#include "scene_status.h"

#include <array>

namespace native_scene {

using scene_status::Phase;
inline constexpr std::array status_cards{Phase::waiting, Phase::starting, Phase::title, Phase::loading, Phase::saved};

// Rasterize the viewer's own labels once. The Vulkan sprite pass presents the cards.
inline Texture make_viewer_status_atlas(bool input_enabled) {
    constexpr int width = 640, card_height = 360, height = card_height * status_cards.size();
    constexpr uint32_t background = 0x00182420;
    constexpr int title_top = card_height * 2, title_left = 168, title_right = width - title_left;
    constexpr int panel_top = title_top + 258, panel_bottom = title_top + 330;
    Texture atlas{.width = width, .height = height, .rgba = std::vector<uint8_t>(width * height * 4), .clamp = true};
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    const HDC dc = CreateCompatibleDC(nullptr);
    const HBITMAP bitmap = dc ? CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
    const HFONT font = CreateFontW(-32, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                  OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                                  DEFAULT_PITCH, L"Segoe UI");
    bool drawn = false;
    if (bitmap && bits && font) {
        const auto previous_bitmap = SelectObject(dc, bitmap);
        const auto previous_font = SelectObject(dc, font);
        auto* pixels = static_cast<uint32_t*>(bits);
        std::fill_n(pixels, width * height, background);
        for (int y = panel_top; y < panel_bottom; ++y)
            std::fill(pixels + y * width + title_left, pixels + y * width + title_right, 0x00132327u);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(232, 243, 234));
        constexpr UINT centered = DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX;
        const auto label = [&](const wchar_t* text, int top, int bottom) {
            RECT area{0, top, width, bottom};
            return DrawTextW(dc, text, -1, &area, centered) != 0;
        };
        drawn = label(L"Waiting for game", 0, card_height) &&
                label(L"Starting game", card_height, card_height * 2) &&
                label(input_enabled ? L"Space    Continue" : L"Awaiting input",
                      panel_top, panel_bottom) &&
                label(L"Loading scene", card_height * 3, card_height * 4) &&
                label(L"Save complete", card_height * 4 + 102, card_height * 4 + 176) &&
                label(input_enabled ? L"Space    Continue" : L"Awaiting input",
                      card_height * 4 + 176, card_height * 4 + 254) && GdiFlush();
        for (int index = 0; index < width * height; ++index) {
            const auto color = pixels[index];
            atlas.rgba[index * 4] = uint8_t(color >> 16);
            atlas.rgba[index * 4 + 1] = uint8_t(color >> 8);
            atlas.rgba[index * 4 + 2] = uint8_t(color);
            const int x = index % width, y = index / width;
            const bool title_card = title_top <= y && y < title_top + card_height;
            const bool title_panel = title_left <= x && x < title_right && panel_top <= y && y < panel_bottom;
            atlas.rgba[index * 4 + 3] = !title_card || title_panel ? 255 : 0;
        }
        SelectObject(dc, previous_font);
        SelectObject(dc, previous_bitmap);
    }
    if (font) DeleteObject(font);
    if (bitmap) DeleteObject(bitmap);
    if (dc) DeleteDC(dc);
    if (!drawn) throw std::runtime_error("cannot draw the native viewer status cards");
    return atlas;
}

inline Sprite viewer_status_sprite(uint32_t texture, Phase phase) {
    const auto card = std::ranges::find(status_cards, phase);
    if (card == status_cards.end()) throw std::invalid_argument("gameplay has no status card");
    const float step = 1.f / status_cards.size();
    const float top = float(card - status_cards.begin()) * step;
    return {texture, {0, 0, 1, 1}, {0, top, 1, top + step}, {1, 1, 1, 1}};
}

}  // namespace native_scene
