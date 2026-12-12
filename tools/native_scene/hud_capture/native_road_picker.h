#pragma once

#include "live_render.h"
#include "live_window.h"
#include "native_capture.h"
#include "road_picker_atlas_layout.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <optional>
#include <string_view>

#if __has_include("live_dialogue_catalog.h") && __has_include("native_dialogue.h")
#include "native_dialogue.h"
#define NX_ROAD_PICKER_LIVE_TEXT 1
#endif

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
inline U ancestor(U pane, std::initializer_list<std::string_view> names) {
    for (const auto name : names) {
        pane = parent(pane);
        if (pane_name(pane).name() != name) return 0;
    }
    return pane;
}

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

#if defined(NX_RUNTIME_ROAD_PICKER) && defined(NX_ROAD_PICKER_LIVE_TEXT)
struct Text {
    Bounds bounds{};
    std::array<char16_t, 48> units{};
    size_t size = 0;
    std::u16string_view view() const { return {units.data(), size}; }
};

struct Guide {
    std::optional<Bounds> background, icon;
    Text text;
    uint8_t alpha = 0;
    char16_t code = 0;
};

struct Labels {
    U frame = 0, root = 0;
    std::optional<Bounds> destination, balloon, beak;
    Text name;
    uint8_t alpha = 0;
    std::array<Guide, 5> guides;
};

inline std::array<Labels, samples.size()> label_frames;

inline Text read_text(U pane, const Bounds& bounds) {
    Text text{bounds};
    const auto page = native_dialogue::read_page(pane);
    if (page && page->size <= text.units.size()) {
        text.size = page->size;
        std::copy_n(page->text.begin(), text.size, text.units.begin());
    }
    return text;
}

inline U item_name_root(U pane) {
    return ancestor(pane, {"N_Invalid_00", "N_Pos_00", "N_InOut_00", "L_ItemName_00",
                           "N_ItemNamePos_00", "RootPane"});
}

inline void observe_labels(U frame, U pane, std::string_view name) {
    const auto capture = name == "W_Base_00" ? ancestor(pane, {"N_Capture_00"}) :
        name == "P_Beak_00" ? ancestor(pane, {"N_BeakPos_00", "N_Capture_00"}) : 0;
    const auto rotation = name == "P_Cap_00" || name == "T_Name_00" ? ancestor(pane, {"N_Rotate_00"}) : 0;
    const auto root = item_name_root(capture ? capture : rotation);
    int guide_index = -1;
    if (!root && (name == "W_Base_00" || name == "T_Icon_00" || name == "T_Text_00")) {
        const auto part = ancestor(pane, {"N_Normal_00", "N_InOut_00"});
        const auto field = pane_name(parent(part));
        const auto part_name = field.name();
        if (part_name.size() == 10 && part_name.starts_with("L_Guide_0") &&
            part_name.back() >= '0' && part_name.back() <= '4' &&
            ancestor(parent(part), {"N_Align_00", "N_InOut_00", "RootPane"}))
            guide_index = part_name.back() - '0';
    }
    if (!root && guide_index < 0) return;
    auto bounds = solved_bounds(pane);
    if (!bounds) return;
    const auto alpha = read<uint8_t>(pane + 0x5a);
    if (capture) {
        const auto extent = read<std::array<float, 2>>(capture + 0x50);
        if (!(extent[0] > 0 && extent[0] <= 1920 && extent[1] > 0 && extent[1] <= 1080)) return;
        for (size_t i = 0; i < bounds->size(); ++i) {
            const auto axis = i % 2;
            (*bounds)[i] = .5f + ((*bounds)[i] - .5f) * (axis ? 1080.f : 1920.f) / extent[axis];
        }
    }
    const auto text = name.starts_with("T_") ? read_text(pane, *bounds) : Text{};
    std::lock_guard lock(picker_mutex);
    auto& sample = label_frames[frame % label_frames.size()];
    if (sample.frame > frame) return;
    if (sample.frame != frame) sample = Labels{frame};
    if (root) {
        if (sample.root && sample.root != root) return;
        sample.root = root;
        if (name == "W_Base_00") sample.balloon = bounds;
        else if (name == "P_Beak_00") sample.beak = bounds;
        else if (name == "P_Cap_00") {
            sample.destination = bounds;
            sample.alpha = alpha;
        } else sample.name = text;
    } else {
        auto& guide = sample.guides[size_t(guide_index)];
        if (name == "W_Base_00") {
            const float half_width = ((*bounds)[2] - (*bounds)[0]) * .5f;
            (*bounds)[0] += half_width;
            (*bounds)[2] += half_width;
            guide.background = bounds;
            guide.alpha = alpha;
        } else if (name == "T_Icon_00" && alpha && text.size == 1) {
            guide.icon = bounds;
            guide.code = text.units[0];
        } else if (name == "T_Text_00") guide.text = text;
    }
}

template<class Add>
inline void append_labels(U frame, U root, int focused, std::vector<NativeSceneLiveSprite>& sprites, const Add& add) {
    using namespace native_scene::road_picker_atlas;
    Labels labels;
    {
        std::lock_guard lock(picker_mutex);
        labels = label_frames[frame % label_frames.size()];
    }
    if (labels.frame != frame) return;
    const auto label = [&](const Text& text, float x, float right, float baseline, const Bounds& color, float size) {
        const auto start = sprites.size();
        native_dialogue::label_sprites(sprites, text.view(), x, right, baseline, color, size);
        sprites.erase(std::remove_if(sprites.begin() + start, sprites.end(), [](const NativeSceneLiveSprite& glyph) {
            return !std::ranges::all_of(glyph.rect, [](float coord) { return coord >= 0.f && coord <= 1.f; });
        }), sprites.end());
    };
    const auto capsule = [&](Bounds rect, Cell left, Cell right, float aspect, const Bounds& color) {
        const auto cap = std::min((rect[2] - rect[0]) * .49f, (rect[3] - rect[1]) * (720.f / 1280.f) * aspect);
        if (cap <= 0.f) return;
        const Cell center{uint16_t(left.x + left.width - 2), left.y, 1, left.height};
        add({rect[0], rect[1], rect[0] + cap, rect[3]}, uv(left), color);
        add({rect[0] + cap, rect[1], rect[2] - cap, rect[3]}, uv(center), color);
        add({rect[2] - cap, rect[1], rect[2], rect[3]}, uv(right), color);
    };
    for (const auto& guide : labels.guides) {
        const auto icon_index = size_t(unsigned(guide.code) - unsigned(first_guide_icon));
        if (!guide.background || !guide.icon || !guide.text.size || !guide.alpha || icon_index >= guide_icons.size())
            continue;
        const float alpha = guide.alpha / 255.f;
        capsule(*guide.background, guide_cap, guide_cap_right, 48.f / 70.f,
                {245.f / 255.f, 247.f / 255.f, 224.f / 255.f, alpha});
        const float x = ((*guide.icon)[0] + (*guide.icon)[2]) * 640.f;
        const float y = ((*guide.icon)[1] + (*guide.icon)[3]) * 360.f;
        const float radius = ((*guide.icon)[2] - (*guide.icon)[0]) * 480.f;
        const Bounds ink{138.f / 255.f, 122.f / 255.f, 104.f / 255.f, alpha};
        add({(x - radius) / 1280.f, (y - radius) / 720.f, (x + radius) / 1280.f, (y + radius) / 720.f},
            uv(guide_icons[icon_index]), ink);
        const auto& text = guide.text;
        const float baseline = (text.bounds[1] + text.bounds[3]) * 360.f + 8.f;
        const float text_left = (text.bounds[0] + text.bounds[2]) * 640.f;
        const float right = std::min((*guide.background)[2] * 1280.f - 4.f, 1279.f);
        float advance = 0.f;
        for (const auto code : text.view()) advance += native_dialogue::find_glyph(code).box[4];
        if (advance > 0.f && right > text_left + 1.f) {
            const float size = std::min((text.bounds[3] - text.bounds[1]) * 15.f, (right - text_left - 1.f) / advance);
            label(text, text_left, right, baseline, ink, size);
        }
    }
    if (labels.root != root || focused < 0 || !labels.destination || !labels.balloon || !labels.name.size ||
        !labels.alpha) return;
    const auto project = [&](Bounds region) {
        for (size_t i = 0; i < region.size(); ++i) {
            const auto axis = i % 2;
            region[i] = std::lerp((*labels.destination)[axis], (*labels.destination)[axis + 2], region[i]);
        }
        return region;
    };
    const float alpha = labels.alpha / 255.f;
    const Bounds backdrop{0.f, 182.f / 255.f, 169.f / 255.f, alpha};
    if (labels.beak) add(project(*labels.beak), uv(label_beak), backdrop);
    capsule(project(*labels.balloon), label_cap, label_cap_right, 1.f, backdrop);
    const auto& text = labels.name;
    const float size = (text.bounds[3] - text.bounds[1]) * 13.f;
    float text_width = 0.f;
    for (const auto code : text.view()) text_width += native_dialogue::find_glyph(code).box[4] * size;
    const float x = (text.bounds[0] + text.bounds[2]) * 640.f - text_width * .5f;
    const float baseline = (text.bounds[1] + text.bounds[3]) * 360.f + 8.f;
    label(text, std::max(x, 1.f), std::min(x + text_width + 1.f, 1279.f), baseline,
          {1.f, 251.f / 255.f, 214.f / 255.f, alpha}, size);
}
#endif

inline void observe(U pane) {
    const U frame = native_capture::frame();
    if (!observing(frame) || !pane) return;
    const auto text = pane_name(pane);
    const auto name = text.name();
#if defined(NX_RUNTIME_ROAD_PICKER) && defined(NX_ROAD_PICKER_LIVE_TEXT)
    if (name == "T_Name_00" || name == "P_Cap_00" || name == "P_Beak_00" || name == "W_Base_00" ||
        name == "T_Icon_00" || name == "T_Text_00") observe_labels(frame, pane, name);
#endif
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
#ifdef NX_ROAD_PICKER_LIVE_TEXT
    append_labels(frame, sample.root, result.focused, sprites, add);
#endif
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

#undef NX_ROAD_PICKER_LIVE_TEXT
