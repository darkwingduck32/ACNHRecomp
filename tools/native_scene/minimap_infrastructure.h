#ifndef NATIVE_SCENE_MINIMAP_INFRASTRUCTURE_H
#define NATIVE_SCENE_MINIMAP_INFRASTRUCTURE_H

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace native_scene::minimap {

enum class Icon : uint32_t {
    player, information_tent, office, airport, museum, market, campsite, tailor, hotel, villager_house, player_house,
    sea_pattern,
};

struct MarkerArt {
    std::string_view part, texture_stem;
    uint32_t type_count;
};

// The Type tracks select texture patterns while retaining the same picture pane.
inline constexpr std::array marker_art{
    MarkerArt{"LMapIconPlayerS", {}, 1},
    MarkerArt{"LMapIconInfoTentS", "MiniMapIconInfTnt", 2},
    MarkerArt{"LMapIconOfficeS", "MiniMapIconOffc", 2},
    MarkerArt{"LMapIconAirportS", "MiniMapIconAir", 2},
    MarkerArt{"LMapIconMuseumS", "MiniMapIconMsm", 2},
    MarkerArt{"LMapIconMarketS", "MiniMapIconMrk", 2},
    MarkerArt{"LMapIconCampS", "MiniMapIconCmp", 2},
    MarkerArt{"LMapIconTailorS", "MiniMapIconTlr", 2},
    MarkerArt{"LMapIconHotelS", "MiniMapIconHotel", 2},
    MarkerArt{"LMapIconNPCHouseS", "MiniMapIconNPC", 3},
    MarkerArt{"LMapIconPlayerHouseS", "MiniMapIconPlyHs", 3},
};
static_assert(marker_art.size() == static_cast<uint32_t>(Icon::sea_pattern));

inline constexpr auto base_marker_count = static_cast<uint32_t>(Icon::sea_pattern) + 1;
inline constexpr auto marker_count = base_marker_count + marker_art.size() - 1 + 2;

constexpr uint32_t marker_texture(Icon icon, uint32_t type = 0) {
    const auto index = static_cast<uint32_t>(icon);
    if (!type) return index;
    if (type == 1) return base_marker_count + index - 1;
    return marker_count - 2 + index - static_cast<uint32_t>(Icon::villager_house);
}

constexpr std::optional<uint32_t> marker_type(Icon icon, std::string_view texture, bool large = false) {
    const auto index = static_cast<uint32_t>(icon);
    if (index >= marker_art.size() || index == 0) return std::nullopt;
    const auto& [part, stem, count] = marker_art[index];
    if (large) {
        if (!texture.starts_with("FullMapIcon")) return std::nullopt;
        texture.remove_prefix(std::string_view("FullMapIcon").size());
        const auto suffix = stem.substr(std::string_view("MiniMapIcon").size());
        if (!texture.starts_with(suffix)) return std::nullopt;
        texture.remove_prefix(suffix.size());
    } else {
        if (!texture.starts_with(stem)) return std::nullopt;
        texture.remove_prefix(stem.size());
    }
    if (texture.size() != 4 || texture.front() != '0' || !texture.ends_with("^t") ||
        texture[1] < '0' || uint32_t(texture[1] - '0') >= count) return std::nullopt;
    return uint32_t(texture[1] - '0');
}

inline constexpr uint32_t sea_pattern_tile_size = 32;
inline constexpr uint32_t sea_pattern_pane_count = 6;

constexpr bool sea_pattern_pane(std::string_view name) {
    constexpr std::string_view prefix = "P_SeaPattern_0";
    return name.size() == prefix.size() + 1 && name.starts_with(prefix) && name.back() >= '0' &&
           name.back() - '0' < sea_pattern_pane_count;
}

constexpr uint32_t sea_pattern_repeats(std::array<float, 2> extent) {
    constexpr auto tile = sea_pattern_tile_size;
    if (extent[1] != tile) return 0;
    if (extent[0] == 4 * tile) return 4;
    if (extent[0] == 2 * tile) return 2;
    return 0;
}

inline std::optional<std::array<float, 4>> picture_rectangle(const std::array<float, 12>& matrix,
                                                           std::array<float, 2> extent, uint32_t origin) {
    if (matrix[1] != 0 || matrix[4] != 0 || matrix[0] <= 0 || matrix[5] <= 0 ||
        origin > 10 || (origin & 3) == 3) return std::nullopt;
    const float width = extent[0] * matrix[0], height = extent[1] * matrix[5];
    const float dx = (origin & 3) == 1 ? 0 : (origin & 3) == 2 ? width : width / 2;
    const float dy = (origin & 12) == 4 ? 0 : (origin & 12) == 8 ? height : height / 2;
    const float left = 0.5f + (matrix[3] - dx) / 1920, right = left + width / 1920;
    const float top = 0.5f - (matrix[7] + dy) / 1080, bottom = top + height / 1080;
    if (!(0 <= left && left < right && right <= 1 && 0 <= top && top < bottom && bottom <= 1)) return std::nullopt;
    return std::array{left, top, right, bottom};
}

struct WindowProfile {
    int width;
    int capture_x;
};

// MapMini's MapPos keys select the standard layout and the two hotel layouts.
inline constexpr std::array<WindowProfile, 3> window_profiles{{{380, 0}, {405, -25}, {405, 0}}};
inline constexpr int window_height = 320;
inline constexpr int atlas_width = window_profiles.back().width + 2;
inline constexpr int atlas_stride = window_height + 2;
inline constexpr int atlas_height = window_profiles.size() * atlas_stride;

constexpr std::array<float, 4> window_uv(uint32_t map_pos) {
    const auto y = map_pos * atlas_stride + 1;
    return {1.f / atlas_width, float(y) / atlas_height,
            float(1 + window_profiles[map_pos].width) / atlas_width, float(y + window_height) / atlas_height};
}

// Preserve the wire UVs used by mini map producers. The viewer resolves them to
// these atlas cells once it has both presentations of the current island.
inline constexpr int full_map_extent = 512;
inline constexpr int island_atlas_width = full_map_extent + 2;
inline constexpr int island_atlas_height = atlas_height + full_map_extent + 2;
inline constexpr std::array<float, 4> full_map_window{0, 0, .5f, .5f};

constexpr bool is_full_map_window(std::span<const float, 4> uv) {
    return uv[0] >= 0.f && uv[1] >= 0.f && uv[2] <= .5f && uv[3] <= .5f &&
           uv[0] < uv[2] && uv[1] < uv[3];
}

constexpr std::array<float, 4> island_atlas_window_uv(uint32_t map_pos) {
    const auto y = map_pos * atlas_stride + 1;
    return {1.f / island_atlas_width, float(y) / island_atlas_height,
            float(1 + window_profiles[map_pos].width) / island_atlas_width,
            float(y + window_height) / island_atlas_height};
}

constexpr std::array<float, 4> island_atlas_full_uv() {
    return {1.f / island_atlas_width, float(atlas_height + 1) / island_atlas_height,
            float(1 + full_map_extent) / island_atlas_width,
            float(atlas_height + 1 + full_map_extent) / island_atlas_height};
}

inline constexpr uint32_t full_marker_offset = marker_count;
enum class FullMapArt : uint32_t {
    background = 2 * marker_count, sea_pattern, resident_panel, selected_place, cursor, side_cursor, end
};

inline std::optional<std::array<float, 4>> window_rectangle(uint32_t map_pos, std::array<float, 2> outer,
        std::array<float, 2> anchor, std::array<float, 2> size, std::array<float, 2> capture) {
    if (map_pos >= window_profiles.size()) return std::nullopt;
    const auto [width, capture_x] = window_profiles[map_pos];
    const auto [right, center_y] = anchor;
    if (size[0] != width || size[1] != window_height || right != outer[0] + 190 || center_y != outer[1] - 5 ||
        capture[0] != outer[0] + capture_x || capture[1] != outer[1]) return std::nullopt;

    const auto left = .5f + (right - width) / 1920, top = .5f - (center_y + window_height / 2) / 1080;
    const auto screen_right = .5f + right / 1920, bottom = .5f - (center_y - window_height / 2) / 1080;
    if (!(0 <= left && left < screen_right && screen_right <= 1 && 0 <= top && top < bottom && bottom <= 1))
        return std::nullopt;
    return std::array{left, top, screen_right, bottom};
}

enum class Structure : uint32_t { empty, plaza, incline, incline_frame, bridge, bridge_frame };

struct Decoration {
    Structure structure{};
    std::array<float, 2> size{}, center{};
    std::array<float, 4> transform{};
    float opacity{};
    bool operator==(const Decoration&) const = default;
};

// One plaza and up to ten bridges and ten inclines, each with an optional frame.
using Infrastructure = std::array<Decoration, 41>;
static_assert(sizeof(Decoration) == 40);

}  // namespace native_scene::minimap

#endif
