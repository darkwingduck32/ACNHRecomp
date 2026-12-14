#pragma once

#include "../snapshot.h"

#include <array>
#include <optional>
#include <string_view>

namespace native_scene {

inline constexpr std::string_view room_probe_window_archive = "IdrMuseumInsect_0";
inline constexpr std::string_view room_probe_window_texture_archive = "IdrShareTexture";
inline constexpr std::string_view room_probe_window_model = "IdrMuseumInsect0DV02";
inline constexpr std::array<std::string_view, 2> room_probe_window_shapes{
    "OutSide__mWindowEnvColor", "OutSide__mWindowEnvTopColor"};
inline constexpr uint32_t room_probe_window_first_shape = 1;

inline constexpr std::optional<size_t> room_probe_window_section_index(
    std::string_view archive, std::string_view model, uint32_t shape) {
    if (archive == room_probe_window_archive && model == room_probe_window_model &&
        shape >= room_probe_window_first_shape && shape - room_probe_window_first_shape < room_probe_window_shapes.size())
        return shape - room_probe_window_first_shape;
    return {};
}

struct RoomProbeWindowVertex {
    std::array<float, 3> position;
    std::array<float, 2> uv;
};

struct RoomProbeWindowSection {
    std::vector<RoomProbeWindowVertex> vertices;
    std::vector<uint32_t> indices;
    std::array<float, 4> gradient_rows;
    float emission_intensity;
};

struct RoomProbeWindowAsset {
    std::array<RoomProbeWindowSection, room_probe_window_shapes.size()> sections;
    Texture gradient;
    static constexpr uint32_t mask_extent = 1024;
    // BC4 UNORM levels in original mip order. The sampled view broadcasts R to every component.
    std::array<std::vector<uint8_t>, 11> emission_mask;
};

}  // namespace native_scene
