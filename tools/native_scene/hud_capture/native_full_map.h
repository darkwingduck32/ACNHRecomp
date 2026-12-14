#pragma once

#include "native_capture.h"
#include "minimap_infrastructure.h"
#include "map_facility_atlas.h"

#if __has_include("live_dialogue_catalog.h")
#include "native_dialogue.h"
#define NX_NATIVE_FULL_MAP_TEXT
#endif

#include <algorithm>
#include <cmath>
#include <initializer_list>

namespace native_full_map {
using native_capture::U;
using Bounds = std::array<float, 4>;

template<class T>
T read(U address) {
    T value{};
    if (address) native_capture::read_metadata(&value, address, sizeof(value));
    return value;
}

inline U parent(U pane) { return pane ? read<U>(pane + 0x18) : 0; }

inline bool named(U pane, std::string_view label) {
    if (!pane) return false;
    auto name = read<std::array<char, 25>>(pane + 0xb0);
    name.back() = 0;
    return label == name.data();
}

inline U ancestor(U pane, std::initializer_list<std::string_view> chain) {
    for (const auto name : chain) {
        pane = parent(pane);
        if (name.starts_with("L_") && named(pane, "RootPane")) pane = parent(pane);
        if (!named(pane, name)) return 0;
    }
    return pane;
}

inline U map_root(U part) {
    return named(part, "L_Map_00") &&
        read<std::array<float, 2>>(part + 0x50) == std::array{1960.f, 1204.f} ?
        ancestor(part, {"N_MapPos_00", "N_Map_00", "N_Center_00", "N_InOut_00", "RootPane"}) : 0;
}

inline std::optional<Bounds> bounds(U pane, uint32_t origin) {
    const auto matrix = read<std::array<float, 12>>(pane + 0x70);
    const auto size = read<std::array<float, 2>>(pane + 0x50);
    if (!(size[0] > 0 && size[1] > 0 && size[0] <= 2450 && size[1] <= 1500 &&
          matrix[0] > 0 && matrix[5] > 0 && std::abs(matrix[1]) < .001f &&
          std::abs(matrix[4]) < .001f) || origin > 10 || (origin & 3) == 3) return {};
    const auto w = size[0] * matrix[0], h = size[1] * matrix[5];
    const auto dx = (origin & 3) == 1 ? 0 : (origin & 3) == 2 ? w : w / 2;
    const auto dy = (origin & 12) == 4 ? 0 : (origin & 12) == 8 ? h : h / 2;
    const auto left = .5f + (matrix[3] - dx) / 1920.f, top = .5f - (matrix[7] + dy) / 1080.f;
    const Bounds result{left, top, left + w / 1920.f, top + h / 1080.f};
    if (!std::ranges::all_of(result, [](float v) { return std::isfinite(v) && v >= -2.f && v <= 3.f; }))
        return {};
    return result;
}

struct Picture {
    Bounds rectangle{};
    uint8_t alpha{};
    explicit operator bool() const { return alpha != 0; }
};

namespace facility_atlas = native_scene::map_facility_atlas;
inline constexpr std::array<std::string_view, 6> facility_layers{
    "P_Base_00", "P_Base_01", "P_Base_02", "P_Icon_02", "P_Icon_00", "P_Icon_01",
};
inline constexpr size_t facility_focus_outline = 1;
inline constexpr size_t facility_first_illustration = 3;

struct FacilityPicture {
    Picture picture;
    Bounds tint{1, 1, 1, 1};
    size_t art{};
};

struct Marker {
    U pane;
    native_scene::minimap::Icon icon;
    Bounds rectangle;
    float alpha;
    uint32_t type;
};

constexpr size_t motif_count = 19;

struct Label {
    Picture pane;
    std::array<char16_t, 256> text;
    uint16_t size;
};

struct Sample {
    U frame{}, root{};
    Picture background, map, residents, selection, cursor;
    bool side_cursor{};
    std::array<Picture, motif_count> motifs;
    std::array<std::array<FacilityPicture, facility_layers.size()>, 7> facilities;
    std::array<Marker, 32> markers;
    size_t marker_count{};
    std::optional<Label> title, selected_place;
    std::array<std::optional<Label>, 13> grid;
};

inline std::mutex mutex;
inline std::array<Sample, 12> samples;

inline Sample& sample_for(U frame, U root) {
    const auto existing = std::ranges::find_if(samples, [&](const Sample& sample) {
        return sample.frame == frame && sample.root == root;
    });
    if (existing != samples.end()) return *existing;
    const auto oldest = std::ranges::min_element(samples, {}, &Sample::frame);
    return *oldest = Sample{.frame = frame, .root = root};
}

inline std::optional<size_t> numbered(std::string_view name, std::string_view prefix, size_t count) {
    if (!name.starts_with(prefix) || name.size() != prefix.size() + 2) return {};
    const auto tens = name[prefix.size()], ones = name.back();
    if (tens < '0' || tens > '9' || ones < '0' || ones > '9') return {};
    const auto index = size_t(tens - '0') * 10 + size_t(ones - '0');
    return index < count ? std::optional{index} : std::nullopt;
}

inline void observe_facility(U frame, U pane, std::string_view name) {
    const auto layer = std::ranges::find(facility_layers, name);
    if (layer == facility_layers.end()) return;
    const auto index = size_t(layer - facility_layers.begin());
    U group = parent(pane);
    if (name == "P_Base_02" && named(group, "P_Base_01")) group = parent(group);
    if (!named(group, index < facility_first_illustration ? "N_Base_00" : "N_Icon_00")) return;
    U part = parent(group);
    if (named(part, "RootPane")) part = parent(part);
    auto part_name = read<std::array<char, 25>>(part + 0xb0);
    part_name.back() = 0;
    const auto button = numbered(part_name.data(), "L_BtnBuild_", 7);
    if (!button) return;
    const auto root = ancestor(part, {"N_BuildingPos_00", "N_Building_00", "N_InOut_00", "RootPane"});
    if (!root) return;

    const auto flags = read<uint32_t>(pane + 0x58);
    const auto opacity = uint8_t(flags >> 16);
    if (!(flags & 1) || !opacity) return;
    for (U active = parent(pane); active && active != root; active = parent(active))
        if (!(read<uint8_t>(active + 0x58) & 1)) return;
    const auto rectangle = bounds(pane, flags >> 24);
    if (!rectangle) return;
    const auto material = read<U>(pane + 0xd8);
    const auto maps = read<U>(material ? material + 0x18 : 0);
    const auto info = read<U>(maps ? maps + 8 : 0);
    const auto record = read<U>(info ? info + 0x10 : 0);
    if (read<uint32_t>(record) != 0x49545242) return;
    const auto address = read<U>(record + 0x60);
    const auto length = read<uint16_t>(address);
    std::array<char, 32> name_bytes{};
    if (!length || length >= name_bytes.size() ||
        !native_capture::read_metadata(name_bytes.data(), address + 2, length)) return;
    const auto texture = std::ranges::find(facility_atlas::pictures, std::string_view(name_bytes.data(), length));
    if (texture == facility_atlas::pictures.end()) return;
    const auto art = size_t(texture - facility_atlas::pictures.begin());
    FacilityPicture picture{{*rectangle, opacity}, {1, 1, 1, 1}, art};
    if (art >= facility_atlas::illustrations) {
        const auto material_color = read<std::array<uint8_t, 4>>(material + 0xc);
        for (size_t i = 0; i < 3; ++i) {
            const float linear = material_color[i] / 255.f;
            picture.tint[i] = linear <= .0031308f ? 12.92f * linear : 1.055f * std::pow(linear, 1.f / 2.4f) - .055f;
        }
    }
    std::lock_guard lock(mutex);
    if (native_capture::frame() == frame) sample_for(frame, root).facilities[*button][index] = picture;
}

inline void observe(U frame, U pane, std::string_view name) {
    if (name.starts_with("P_Base_") || name.starts_with("P_Icon_")) observe_facility(frame, pane, name);
    const auto motif = numbered(name, "P_SeaPattern_", motif_count);
    const auto grid = numbered(name, "T_Line_", 13);
    U root{};
    if (name == "P_Base_00" && read<std::array<float, 2>>(pane + 0x50) == std::array{2450.f, 1500.f})
        root = ancestor(pane, {"N_InOut_00", "RootPane"});
    else if (name == "P_Capture_00" && read<std::array<float, 2>>(pane + 0x50) == std::array{1024.f, 1024.f})
        root = map_root(ancestor(pane, {"N_Map_00", "L_Map_00"}));
    else if (motif)
        root = ancestor(pane, {"N_Pattern_00", "N_InOut_00", "RootPane"});
    else if (name == "T_Title_00")
        root = ancestor(pane, {"W_TopFrame_01", "N_Center_01", "N_InOut_00", "RootPane"});
    else if (name == "P_BtnBase_00")
        root = ancestor(pane, {"N_Resident_00", "N_InOut_00", "RootPane"});
    else if (name == "T_Name_00" || name == "P_Cap_00")
        root = name == "T_Name_00" ?
            ancestor(pane, {"N_Name_00", "N_Balloon_00", "N_All_00", "L_IconName_00",
                            "N_IconName_00", "N_Map_00", "N_Center_00", "N_InOut_00", "RootPane"}) :
            ancestor(pane, {"N_Balloon_00", "N_All_00", "L_IconName_00",
                            "N_IconName_00", "N_Map_00", "N_Center_00", "N_InOut_00", "RootPane"});
    else if (grid)
        root = map_root(ancestor(pane, {"N_Line_00", "N_Map_00", "L_Map_00"}));
    else if (name == "P_Cursor_00" || name == "P_Side_00") {
        U part = parent(pane);
        for (unsigned depth = 0; part && depth < 8 && !named(part, "L_Cursor_00"); ++depth)
            part = parent(part);
        if (named(part, "L_Cursor_00") && named(parent(part), "RootPane")) root = parent(part);
    }
    if (!root) return;

    const auto flags = read<uint32_t>(pane + 0x58);
    const auto opacity = uint8_t(flags >> 16);
    if (!(flags & 1) || !opacity) return;
    const auto rectangle = bounds(pane, flags >> 24);
    if (!rectangle) return;
    const Picture picture{*rectangle, opacity};
#ifdef NX_NATIVE_FULL_MAP_TEXT
    const auto text = name.starts_with("T_") ? native_dialogue::read_page(pane) : std::nullopt;
#endif
    std::lock_guard lock(mutex);
    if (native_capture::frame() != frame) return;
    auto& sample = sample_for(frame, root);
    if (name == "P_Base_00") sample.background = picture;
    else if (name == "P_Capture_00") sample.map = picture;
    else if (name == "P_BtnBase_00") sample.residents = picture;
    else if (name == "P_Cap_00") sample.selection = picture;
    else if (name == "P_Cursor_00" || name == "P_Side_00") {
        sample.cursor = picture;
        sample.side_cursor = name == "P_Side_00";
    }
    else if (motif) sample.motifs[*motif] = picture;
#ifdef NX_NATIVE_FULL_MAP_TEXT
    else if (text && text->size) {
        auto& label = grid ? sample.grid[*grid] : name == "T_Title_00" ? sample.title : sample.selected_place;
        label = Label{picture, text->text, text->size};
    }
#endif
}

inline void marker(U frame, U root, Marker value) {
    std::lock_guard lock(mutex);
    if (native_capture::frame() != frame) return;
    auto& sample = sample_for(frame, root);
    const auto markers = std::span(sample.markers.data(), sample.marker_count);
    const auto existing = std::ranges::find(markers, value.pane, &Marker::pane);
    if (existing != markers.end()) {
        *existing = value;
    } else if (sample.marker_count < sample.markers.size()) {
        sample.markers[sample.marker_count++] = value;
    }
}

inline std::optional<Sample> window(U frame) {
    std::lock_guard lock(mutex);
    const auto sample = std::ranges::find_if(samples, [&](const Sample& value) {
        return value.frame == frame && value.background && value.map;
    });
    if (sample == samples.end()) return {};
    return *sample;
}

}  // namespace native_full_map
