#pragma once

#include "live_render.h"
#include "live_window.h"
#include "native_capture.h"
#include "road_picker_atlas_layout.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string_view>

namespace native_road_picker {
using native_capture::U;
using native_capture::read_metadata;
using Bounds = std::array<float, 4>;

struct Panel { Bounds rect, uv; };
struct Option { Bounds rect; std::array<Bounds, 4> uv; };
#include "live_road_picker_catalog.h"

inline constexpr size_t path_count = 10;
inline constexpr size_t control_count = path_count + 2;
#ifndef NX_RUNTIME_ROAD_PICKER
static_assert(options.size() == control_count);
#else
static_assert(native_scene::road_picker_atlas::controls == control_count);
#endif

inline bool observing(U frame) {
    static const bool enabled = [] {
        const char* setting = std::getenv("NX_NATIVE_SCENE_LIVE_ROAD_PICKER");
        return setting && std::string_view(setting) == "1";
    }();
    return enabled && native_capture::live::frame_window().contains(frame);
}

template<class T>
inline T read(U address) {
    T value{};
    if (address) read_metadata(&value, address, sizeof(value));
    return value;
}

struct PaneName {
    std::array<char, 25> text{};
    std::string_view name() const { return text.data(); }
};

inline PaneName pane_name(U pane) {
    auto value = pane ? read<PaneName>(pane + 0xb0) : PaneName{};
    value.text.back() = 0;
    return value;
}

inline U parent(U pane) { return pane ? read<U>(pane + 0x18) : 0; }

#ifdef NX_RUNTIME_ROAD_PICKER
inline std::optional<Bounds> solved_bounds(U pane, float inset = 1.f) {
    const auto matrix = read<std::array<float, 12>>(pane + 0x70);
    const auto size = read<std::array<float, 2>>(pane + 0x50);
    constexpr auto finite = [](float value) { return std::isfinite(value); };
    if (!std::ranges::all_of(matrix, finite) || !std::ranges::all_of(size, finite) ||
        size[0] <= 0 || size[1] <= 0 || size[0] > 1920 || size[1] > 1080) return {};
    const float x = .5f + matrix[3] / 1920.f;
    const float y = .5f - matrix[7] / 1080.f;
    const float half_x = inset * (std::abs(matrix[0]) * size[0] + std::abs(matrix[1]) * size[1]) / 3840.f;
    const float half_y = inset * (std::abs(matrix[4]) * size[0] + std::abs(matrix[5]) * size[1]) / 2160.f;
    if (half_x <= 0 || half_y <= 0 || half_x > .65f || half_y > .65f ||
        x < -1 || x > 2 || y < -1 || y > 2) return {};
    return Bounds{x - half_x, y - half_y, x + half_x, y + half_y};
}
#endif

struct Button {
    U root = 0;
    size_t index = 0;
};

inline std::optional<Button> button(U part) {
    const auto name = pane_name(part);
    const auto pane = name.name();
    U group = parent(part);
    size_t index;
    if (pane.starts_with("L_SelectBtn_0") && pane.size() == 14 && pane.back() >= '0' && pane.back() <= '9') {
        if (pane_name(group).name() != "N_InOut_00") return {};
        index = size_t(pane.back() - '0');
    } else if (pane == "L_RoadRiverBtn_00" || pane == "L_RoadCliff_00") {
        const bool cliff = pane == "L_RoadCliff_00";
        if (pane_name(group).name() != (cliff ? "N_null_02" : "N_null_01")) return {};
        group = parent(group);
        if (pane_name(group).name() != (cliff ? "N_InOutEtcBtn_01" : "N_InOutEtcBtn_00")) return {};
        index = path_count + cliff;
    } else return {};
    const U root = parent(group);
    if (pane_name(root).name() != "RootPane") return {};
    return Button{root, index};
}

struct Sample {
    U frame = 0, root = 0;
    bool conflict = false;
    std::optional<uint8_t> opacity;
    std::array<std::optional<bool>, control_count> available{};
    std::array<std::optional<float>, control_count> focus{};
#ifdef NX_RUNTIME_ROAD_PICKER
    std::optional<Bounds> panel;
    std::optional<Bounds> paper_in_capture;
    uint8_t panel_alpha = 0;
    std::array<std::optional<Bounds>, control_count> bounds{};
#endif
};

inline std::mutex picker_mutex;
inline std::array<Sample, 4> samples;

#ifdef NX_RUNTIME_ROAD_PICKER
struct Cursor { U frame; Bounds bounds; uint8_t alpha; bool conflict; };
inline std::array<Cursor, samples.size()> cursors;
#endif

inline void observe(U pane) {
    const U frame = native_capture::frame();
    if (!observing(frame) || !pane) return;
    const auto text = pane_name(pane);
    const auto name = text.name();
#ifdef NX_RUNTIME_ROAD_PICKER
    if (name == "P_Cursor_00") {
        U root = pane;
        for (const auto ancestor : {"N_Loop_00", "N_Cursor_00", "N_Normal_00", "W_Resize_00",
                                    "N_Select_00", "RootPane"}) {
            root = parent(root);
            if (pane_name(root).name() != ancestor) return;
        }
        const auto bounds = solved_bounds(pane);
        const auto alpha = read<uint8_t>(pane + 0x5a);
        if (!bounds || !alpha) return;
        std::lock_guard lock(picker_mutex);
        auto& cursor = cursors[frame % cursors.size()];
        if (cursor.frame > frame) return;
        if (cursor.frame < frame) cursor = Cursor{frame, *bounds, alpha, false};
        else cursor.conflict |= cursor.bounds != *bounds || cursor.alpha != alpha;
        return;
    }
    if (name == "P_Capture_00") {
        U root = pane;
        for (const auto ancestor : {"N_InOutBG_00", "N_Size_00", "N_Main_00", "RootPane"}) {
            root = parent(root);
            if (pane_name(root).name() != ancestor) return;
        }
        const auto bounds = solved_bounds(pane);
        const auto alpha = read<uint8_t>(pane + 0x5a);
        if (!bounds || !alpha) return;
        std::lock_guard lock(picker_mutex);
        auto& sample = samples[frame % samples.size()];
        if (sample.frame > frame) return;
        if (sample.frame != frame) sample = Sample{frame, root};
        if (sample.root != root || (sample.panel && (sample.panel != bounds || sample.panel_alpha != alpha))) {
            sample.conflict = true;
        } else {
            sample.panel = bounds;
            sample.panel_alpha = alpha;
        }
        return;
    }
    if (name == "P_Base20_00") {
        U root = pane;
        U capture = 0;
        for (const auto ancestor : {"N_BaseIn_00", "N_20_00", "N_ChgScale_00", "N_Capture_00",
                                    "N_Size_00", "N_Main_00", "RootPane"}) {
            root = parent(root);
            if (pane_name(root).name() != ancestor) return;
            if (std::string_view(ancestor) == "N_Capture_00") capture = root;
        }
        auto region = solved_bounds(pane);
        if (!region) return;
        const auto size = read<std::array<float, 2>>(capture + 0x50);
        if (!(size[0] > 0 && size[0] <= 1920 && size[1] > 0 && size[1] <= 1080)) return;
        // This layout subtree is evaluated in the offscreen capture's local coordinates.
        for (size_t i = 0; i < region->size(); ++i) {
            const auto axis = i % 2;
            (*region)[i] = .5f + ((*region)[i] - .5f) * (axis ? 1080.f : 1920.f) / size[axis];
        }
        std::lock_guard lock(picker_mutex);
        auto& sample = samples[frame % samples.size()];
        if (sample.frame > frame) return;
        if (sample.frame != frame) sample = Sample{frame, root};
        if (sample.root != root || (sample.paper_in_capture && sample.paper_in_capture != region)) {
            sample.conflict = true;
        } else {
            sample.paper_in_capture = region;
        }
        return;
    }
#endif
    const bool availability = name == "N_Valid_00";
    const bool path_focus = name == "N_Select_00";
    const bool left_focus = name == "N_Select_03";
    const bool right_focus = name == "N_Select_04";
    if (!(availability || path_focus || left_focus || right_focus)) return;

    U section = parent(pane);
    if (path_focus) {
        if (pane_name(section).name() != "N_Valid_00") return;
        section = parent(section);
    } else if (left_focus || right_focus) {
        section = parent(parent(parent(parent(section))));
    }
    const auto entry = button(section);
    if (!entry || (path_focus && entry->index >= path_count) ||
        (left_focus && entry->index != path_count) || (right_focus && entry->index != path_count + 1)) return;
    const auto alpha = read<uint8_t>(pane + 0x59);
    const auto page_alpha = entry->index < path_count ? read<uint8_t>(parent(section) + 0x5a) : 0;
    float weight = float(alpha) / 255.f;
    if (path_focus) {
        const auto scale = read<float>(section + 0x70);
        if (!(scale > 0)) return;
        weight = read<float>(pane + 0x70) / scale;
        if (!std::isfinite(weight)) return;
    }
    std::lock_guard lock(picker_mutex);
    auto& sample = samples[frame % samples.size()];
    if (sample.frame > frame) return;
    if (sample.frame != frame) sample = Sample{frame, entry->root};
    if (sample.root != entry->root) {
        sample.conflict = true;
        return;
    }
    if (entry->index < path_count) {
        if (sample.opacity) sample.conflict |= *sample.opacity != page_alpha;
        sample.opacity = page_alpha;
    }
    if (availability) {
        auto& valid = sample.available[entry->index];
        if (valid) sample.conflict |= *valid != (alpha != 0);
        valid = alpha != 0;
#ifdef NX_RUNTIME_ROAD_PICKER
        sample.bounds[entry->index] = solved_bounds(section, entry->index < path_count ? 170.f / 192.f : .95f);
#endif
    } else {
        auto& focus = sample.focus[entry->index];
        if (focus) sample.conflict |= std::abs(*focus - weight) > 0.001f;
        focus = weight;
    }
}

struct Result { unsigned available; int focused; unsigned opacity; };

inline std::optional<Result> append(U frame, std::vector<NativeSceneLiveSprite>& sprites,
                                    [[maybe_unused]] float season = 0.f) {
    if (!observing(frame)) return {};
    Sample sample;
#ifdef NX_RUNTIME_ROAD_PICKER
    Cursor glove{};
#endif
    {
        std::lock_guard lock(picker_mutex);
        sample = samples[frame % samples.size()];
#ifdef NX_RUNTIME_ROAD_PICKER
        glove = cursors[frame % cursors.size()];
#endif
    }
    if (sample.frame != frame || sample.conflict) return {};
    const auto add = [&](const Bounds& rect, const Bounds& uv, const Bounds& tint) {
        if (rect[2] <= 0 || rect[3] <= 0 || rect[0] >= 1 || rect[1] >= 1) return;
        NativeSceneLiveSprite sprite{atlas_texture};
        for (size_t i = 0; i < 4; ++i) {
            const auto axis = i % 2;
            sprite.rect[i] = std::clamp(rect[i], 0.f, 1.f);
            sprite.uv[i] = std::lerp(uv[axis], uv[axis + 2],
                                    (sprite.rect[i] - rect[axis]) / (rect[axis + 2] - rect[axis]));
        }
        std::ranges::copy(tint, sprite.rgba);
        sprites.push_back(sprite);
    };
#ifdef NX_RUNTIME_ROAD_PICKER
    using namespace native_scene::road_picker_atlas;
    if (sample.panel && sample.paper_in_capture) {
        auto paper = *sample.panel;
        for (size_t i = 0; i < paper.size(); ++i) {
            const auto axis = i % 2;
            paper[i] = std::lerp((*sample.panel)[axis], (*sample.panel)[axis + 2], (*sample.paper_in_capture)[i]);
        }
        add(paper, uv(panel), {1, 1, 1, float(sample.panel_alpha) / 255.f});
    }
    if (!std::ranges::all_of(sample.bounds, [](const auto& bounds) { return bounds.has_value(); })) return {};
#endif
    if (!sample.opacity.value_or(0)) return {};
    Result result{0, -1, *sample.opacity};
    unsigned focus_count = 0;
    for (size_t i = 0; i < control_count; ++i) {
        if (!sample.available[i] || !sample.focus[i]) return {};
        if (*sample.available[i]) result.available |= 1u << i;
        // The path focus scales a pane, while permit focus changes its alpha.
        if (*sample.focus[i] < (i < path_count ? .98f : .90f)) continue;
        ++focus_count;
        result.focused = static_cast<int>(i);
    }
    if (focus_count != 1) result.focused = -1;
    const float opacity = float(result.opacity) / 255.f;
#ifdef NX_RUNTIME_ROAD_PICKER
    const auto phase = std::isfinite(season) ? std::clamp(season, 0.f, 1.f) : 0.f;
    const auto band = static_cast<size_t>(std::lround(phase * (season_bands - 1)));
    for (size_t i = 0; i < control_count; ++i) {
        auto bounds = *sample.bounds[i];
        const float bright = *sample.available[i] ? 1.f : .43f;
        const bool locked_path = i < path_count && !*sample.available[i];
        const float scale = locked_path ? 52.f / 170.f :
            i < path_count ? std::clamp(*sample.focus[i], .7f, 1.17f) :
                             1.f + .13f * std::clamp(*sample.focus[i], 0.f, 1.f);
        for (size_t axis = 0; axis < 2; ++axis) {
            const float center = (bounds[axis] + bounds[axis + 2]) * .5f;
            bounds[axis] = center + scale * (bounds[axis] - center);
            bounds[axis + 2] = center + scale * (bounds[axis + 2] - center);
        }
        if (locked_path) {
            add(bounds, uv(int(i) == result.focused ? locked_focused : locked), {1, 1, 1, opacity});
        } else {
            add(bounds, uv(option(i, band)), {bright, bright, bright, opacity});
        }
    }
    if (result.focused >= 0 && glove.frame == frame && !glove.conflict) {
        const auto& option = *sample.bounds[size_t(result.focused)];
        const auto x_offset = ((glove.bounds[0] + glove.bounds[2]) - (option[0] + option[2])) * .5f;
        const auto y_offset = ((glove.bounds[1] + glove.bounds[3]) - (option[1] + option[3])) * .5f;
        if (std::abs(x_offset) < .10f && std::abs(y_offset) < .14f)
            add(glove.bounds, uv(cursor), {1, 1, 1, float(glove.alpha) / 255.f});
    }
#else
    const Bounds tint{1, 1, 1, opacity};
    add(panel.rect, panel.uv, tint);
    for (size_t i = 0; i < control_count; ++i) {
        const size_t state = (*sample.available[i] ? 0 : 2) + (int(i) == result.focused);
        add(options[i].rect, options[i].uv[state], tint);
    }
#endif
    return result;
}
}
