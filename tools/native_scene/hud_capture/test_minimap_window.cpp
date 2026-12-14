#include "../minimap_infrastructure.h"

#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
using namespace native_scene::minimap;

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void check_window(uint32_t key, float width, float capture_x) {
    const auto rectangle = window_rectangle(key, {746, -353}, {936, -358}, {width, 320}, {capture_x, -353});
    require(rectangle == std::array{.5f + (936.f - width) / 1920, .5f + 198.f / 1080,
                                     .5f + 936.f / 1920, .5f + 518.f / 1080},
            "the minimap window did not use the solved right anchor and width");
    require(!window_rectangle(key, {746, -353}, {936, -358}, {width, 320}, {capture_x + 1, -353}),
            "a minimap window with incorrect map-to-frame alignment was accepted");

    const auto [u0, v0, u1, v1] = window_uv(key);
    require(std::lround(u0 * 407) == 1 && std::lround(u1 * 407) == width + 1 &&
            std::lround(v0 * 966) == 322 * key + 1 && std::lround(v1 * 966) == 322 * key + 321,
            "the minimap window selected the wrong atlas bounds");
}

void check_sea_pattern() {
    require(sea_pattern_pane("P_SeaPattern_00") && sea_pattern_pane("P_SeaPattern_05") &&
            !sea_pattern_pane("P_SeaPattern_06") && !sea_pattern_pane("P_SeaPattern_000"),
            "only the authored sea pattern panes should select the mask");
    require(sea_pattern_repeats({128, 32}) == 4 && sea_pattern_repeats({64, 32}) == 2 &&
            !sea_pattern_repeats({96, 32}) && !sea_pattern_repeats({128, 16}),
            "the standard and hotel sea pattern extents should preserve the source tile size");

    std::array<float, 12> solved{.6f, 0, 0, 903, 0, .6f, 0, -300, 0, 0, 1, 0};
    const auto rectangle = picture_rectangle(solved, {64, 32}, 8);
    require(rectangle && std::abs((*rectangle)[0] - (.5f + (903 - 19.2f) / 1920)) < 1e-6f &&
            std::abs((*rectangle)[1] - (.5f + (300 - 19.2f) / 1080)) < 1e-6f &&
            std::abs((*rectangle)[3] - (.5f + 300.f / 1080)) < 1e-6f,
            "sea motifs should use the solved transform and bottom-centered anchor");
    solved[1] = 1;
    require(!picture_rectangle(solved, {64, 32}, 8), "a rotated picture was accepted as screen-aligned");
}

void check_marker_patterns() {
    require(marker_type(Icon::museum, "MiniMapIconMsm00^t") == 0 &&
            marker_type(Icon::museum, "MiniMapIconMsm01^t") == 1 &&
            marker_type(Icon::villager_house, "MiniMapIconNPC02^t") == 2 &&
            marker_type(Icon::player_house, "MiniMapIconPlyHs02^t") == 2,
            "missing an authored building texture pattern");
    require(!marker_type(Icon::museum, "MiniMapIconMsm02^t") &&
            !marker_type(Icon::museum, "MiniMapIconOffc01^t") &&
            !marker_type(Icon::player, "MiniMapIconMsm01^t") &&
            !marker_type(Icon::sea_pattern, "MiniMapIconMsm01^t"),
            "a material outside the marker's texture patterns was accepted");
    std::array<bool, marker_count> occupied{};
    occupied[marker_texture(Icon::sea_pattern)] = true;
    for (uint32_t i = 0; i < marker_art.size(); ++i) {
        for (uint32_t type = 0; type < marker_art[i].type_count; ++type) {
            const auto slot = marker_texture(static_cast<Icon>(i), type);
            require(slot < occupied.size() && !occupied[slot] && (type != 0 || slot == i),
                    "marker texture patterns overwrote existing atlas slots");
            occupied[slot] = true;
        }
    }
    for (const auto used : occupied) require(used, "marker atlas has an unused slot");
}

void check_full_map() {
    require(is_full_map_window(full_map_window) &&
            is_full_map_window(std::array{0.f, .02f, .5f, .48f}),
            "full map window lost the clipped selector");
    require(!is_full_map_window(std::array{0.f, 0.f, 1.f, 1.f}), "full map matched the legacy minimap");
    for (uint32_t key = 0; key < window_profiles.size(); ++key) {
        require(!is_full_map_window(window_uv(key)) &&
                island_atlas_window_uv(key)[3] < island_atlas_full_uv()[1],
                "full map overlapped the minimap atlas");
    }
    require(marker_type(Icon::museum, "FullMapIconMsm01^t", true) == 1 &&
            marker_type(Icon::villager_house, "FullMapIconNPC02^t", true) == 2 &&
            !marker_type(Icon::museum, "MiniMapIconMsm01^t", true) &&
            !marker_type(Icon::museum, "FullMapIconMsm01^t"),
            "full map and minimap marker families were mixed");
}
}

int main() try {
    check_window(0, 380, 746);
    check_window(1, 405, 721);
    check_window(2, 405, 746);
    check_sea_pattern();
    check_marker_patterns();
    check_full_map();
    require(!window_rectangle(1, {746, -353}, {936, -358}, {380, 320}, {746, -353}),
            "a hotel selection accepted stale standard geometry");
    require(!window_rectangle(UINT32_MAX, {746, -353}, {936, -358}, {380, 320}, {746, -353}),
            "an unobserved map selection was accepted");
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
