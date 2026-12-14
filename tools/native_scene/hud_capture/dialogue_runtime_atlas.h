#pragma once

#include "clock_runtime_atlas.h"
#include "pocket_atlas_layout.h"

#include <fstream>

namespace native_scene {

inline void paint_pocket_artwork(Texture& atlas, const PocketArtwork& art) {
    using pocket_atlas::Cell;
    const auto paint = [&](Cell cell, const Texture& source, bool mirror_x, bool mirror_y,
                           std::array<uint8_t, 3> pigment = {255, 255, 255}) {
        for (unsigned y = 0; y < cell.height; ++y) {
            const auto row = mirror_y ? std::min(y, cell.height - 1 - y) : y;
            const auto v = (row + .5) * source.height * (mirror_y ? 2. : 1.) / cell.height - .5;
            for (unsigned x = 0; x < cell.width; ++x) {
                const auto col = mirror_x ? std::min(x, cell.width - 1 - x) : x;
                const auto u = (col + .5) * source.width * (mirror_x ? 2. : 1.) / cell.width - .5;
                const auto pixel = (size_t(cell.y + y) * atlas.width + cell.x + x) * 4;
                for (unsigned c = 0; c < 4; ++c) {
                    const auto channel = clock_detail::sample(u, v, [&](int src_x, int src_y) {
                        const auto sx = std::clamp(src_x, 0, int(source.width) - 1);
                        const auto sy = std::clamp(src_y, 0, int(source.height) - 1);
                        return source.rgba[(size_t(sy) * source.width + sx) * 4 + c];
                    });
                    atlas.rgba[pixel + c] = c < 3 ? uint8_t(unsigned(channel) * pigment[c] / 255) : channel;
                }
            }
        }
    };
    for (size_t i = 0; i < art.panels.size(); ++i)
        paint(pocket_atlas::panels[i], art.panels[i], true, false, {255, 249, 227});
    paint(pocket_atlas::slot, art.slot, false, false, {218, 194, 169});
    paint(pocket_atlas::equipped, art.equipped, false, false);
    paint(pocket_atlas::cursor, art.cursor, false, false);
    paint(pocket_atlas::action_panel, art.action_panel, true, true, {251, 213, 88});
    paint(pocket_atlas::wallet_base, art.wallet_base, true, false);
    paint(pocket_atlas::wallet_icon, art.wallet_icon, false, false);
    paint(pocket_atlas::clothing_base, art.clothing_base, true, false);
    paint(pocket_atlas::clothing_icon, art.clothing_icon, false, false);
    paint(pocket_atlas::clothing_panel, art.action_panel, true, true, {252, 233, 157});
    paint(pocket_atlas::item_balloon, art.item_balloon, true, false);
}

inline Texture load_dialogue_atlas(const std::filesystem::path& romfs, const std::filesystem::path& manifest,
                                   uint32_t expected_slot) {
    using namespace clock_detail;
    constexpr uint32_t extent = pocket_atlas::extent;
    Texture atlas{extent, extent, std::vector<uint8_t>(size_t(extent) * extent * 4, 255), false, true};
    for (size_t i = 3; i < atlas.rgba.size(); i += 4) atlas.rgba[i] = 0;

    const auto backdrop = GameLayout(romfs, "MsgWin").art("P_Base_00", GameLayoutArt::dialogue_mask);
    const auto name = GameLayout(romfs, "MsgWin").art("W_NameBase_00", GameLayoutArt::dialogue_mask);
    const auto cursor = GameLayout(romfs, "LAbtn").art("P_pict_00", GameLayoutArt::dialogue_mask);
    constexpr Rect body_cell{0, 0, 934, 280}, name_cell{0, 282, 176, 54}, cursor_cell{178, 282, 44, 44};
    paint(atlas, body_cell, [&](int x, int y) {
        // The picture spans two copies of the original half, using mirrored addressing.
        const auto inward = std::min(x, int(body_cell.width) - 1 - x);
        const auto u = (inward + .5) * backdrop.width * 2. / body_cell.width - .5;
        const auto v = (y + .5) * backdrop.height / body_cell.height - .5;
        return sample_mask(backdrop, u, v);
    });
    paint(atlas, name_cell, [&](int x, int y) {
        // Stretch only the center of the authored window cap to make the name strip.
        const auto inward = std::min(x, int(name_cell.width) - 1 - x);
        const auto cap = std::min((inward + .5) * name.height / name_cell.height - .5, double(name.width - 1));
        return sample_mask(name, cap, (y + .5) * name.height / name_cell.height - .5);
    });
    paint(atlas, cursor_cell, [&](int x, int y) {
        return sample_mask(cursor, (x + .5) * cursor.width / cursor_cell.width - .5,
                                  (y + .5) * cursor.height / cursor_cell.height - .5);
    });
    constexpr std::array<uint8_t, 4> menu_color{19, 27, 32, 249};
    std::ranges::copy(menu_color, atlas.rgba.begin() + (2 * extent + 945) * 4);
    paint_pocket_artwork(atlas, read_pocket_artwork(romfs));

    std::ifstream input(manifest);
    uint32_t slot{};
    if (!(input >> slot) || slot != expected_slot)
        throw std::invalid_argument("runtime dialogue atlas slot differs from the asset catalog");
    LayoutFont font;
    font.open(read_dialogue_font(romfs), L"nintendoP_RodinNTLG-EB_003");
    font.set_size(36);
    size_t count{};
    uint32_t previous{};
    while ((input >> std::ws).peek() != std::char_traits<char>::eof()) {
        uint32_t code{}, x{}, y{}, width{}, height{};
        if (!(input >> code >> x >> y >> width >> height) || ++count > 512 ||
            code <= previous || code > 0xffff || x >= extent || y < 350 || y >= extent ||
            !width || !height || width > 40 || height > 45 || width > extent - x || height > extent - y)
            throw std::invalid_argument("invalid runtime dialogue glyph cell");
        previous = code;
        const Rect cell{uint16_t(x), uint16_t(y), uint16_t(width), uint16_t(height)};
        paint_glyph(atlas, cell, font.glyph(code, true), false);
    }
    if (!count) throw std::invalid_argument("runtime dialogue atlas has no glyphs");
    return atlas;
}

}  // namespace native_scene
