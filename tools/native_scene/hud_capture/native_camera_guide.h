#pragma once

#include "camera_guide_atlas.h"
#include "camera_filter_atlas.h"
#include "native_road_picker.h"

#include <atomic>
#include <span>

namespace native_camera_guide {

using namespace native_road_picker;
namespace atlas = native_scene::camera_guide_atlas;
using native_scene::layout_atlas::Cell;

enum class Layer { border, finder, filter_plate, frame_plate, gauge, picture, indicator };
enum class LabelRole { button, filter, frame };

struct Paint {
    Bounds rect{}, tint{};
    Cell art{};
    Layer layer{};
};

struct Label {
    Text value;
    uint8_t alpha{};
    LabelRole role{};
    bool alternate{};
};

struct Guide {
    U frame{}, root{};
    std::array<Paint, 48> artwork;
    std::array<Label, 20> labels;
    size_t picture_count{}, label_count{};
};

struct Footer {
    U frame{};
    std::array<native_road_picker::Guide, 5> controls;
};

inline std::mutex mutex;
inline std::array<Guide, 4> guides;
inline std::array<Footer, guides.size()> footers;
inline std::atomic<U> painted_frame;
inline std::atomic<U> camera_module;

inline std::optional<Bounds> authored_bounds(U pane, uint32_t origin) {
    auto rect = solved_bounds(pane);
    if (!rect || origin > 10 || (origin & 3) == 3) return {};
    const float half_width = ((*rect)[2] - (*rect)[0]) / 2;
    const float half_height = ((*rect)[3] - (*rect)[1]) / 2;
    const float x = (origin & 3) == 1 ? half_width : (origin & 3) == 2 ? -half_width : 0.f;
    const float y = (origin & 12) == 4 ? half_height : (origin & 12) == 8 ? -half_height : 0.f;
    return Bounds{(*rect)[0] + x, (*rect)[1] + y, (*rect)[2] + x, (*rect)[3] + y};
}

inline U guide_root(U pane, bool border) {
    auto ancestor_pane = parent(pane);
    for (size_t depth = 0; ancestor_pane && depth != 18; ++depth, ancestor_pane = parent(ancestor_pane)) {
        if (!(read<uint8_t>(ancestor_pane + 0x58) & 1)) return 0;
        const auto field = pane_name(ancestor_pane);
        const auto name = field.name();
        if (!border && name == "N_Guide_00") return ancestor(ancestor_pane, {"N_InOut_00", "RootPane"});
        if (border && name == "N_Frame_00") return ancestor(ancestor_pane, {"N_InOut_00", "RootPane"});
        if (name == "RootPane") break;
    }
    return 0;
}

inline std::optional<Cell> bound_art(U material) {
    const auto maps = read<U>(material ? material + 0x18 : 0);
    const auto info = read<U>(maps ? maps + 8 : 0);
    const auto record = read<U>(info ? info + 0x10 : 0);
    if (read<uint32_t>(record) != 0x49545242) return {};
    const auto address = read<U>(record + 0x60);
    const auto length = read<uint16_t>(address);
    std::array<char, 48> name{};
    if (!length || length >= name.size() || !read_metadata(name.data(), address + 2, length)) return {};
    const auto found = std::ranges::find(atlas::pictures, std::string_view(name.data(), length), &atlas::Artwork::name);
    return found == atlas::pictures.end() ? std::nullopt : std::optional{found->cell};
}

inline Bounds tint(U color, uint8_t alpha) {
    const auto linear = read<std::array<uint8_t, 3>>(color);
    Bounds rgba{1, 1, 1, alpha / 255.f};
    for (unsigned c = 0; c < linear.size(); ++c) {
        const float v = linear[c] / 255.f;
        rgba[c] = v <= .0031308f ? 12.92f * v : 1.055f * std::pow(v, 1.f / 2.4f) - .055f;
    }
    return rgba;
}

inline void observe_footer(U frame, U pane, std::string_view name) {
    const auto last_painted = painted_frame.load(std::memory_order_relaxed);
    if (!last_painted || (last_painted != frame && last_painted + 1 != frame)) return;
    const auto part = name == "T_Text_02" ? ancestor(pane, {"T_Text_00", "N_Normal_00", "N_InOut_00"}) :
                    ancestor(pane, {"N_Normal_00", "N_InOut_00"});
    if (!part) return;
    const auto layout = parent(part);
    const auto field = pane_name(layout);
    const auto label = field.name();
    if (label.size() != 10 || !label.starts_with("L_Guide_0") || label.back() < '0' || label.back() > '4' ||
        !ancestor(layout, {"N_Align_00", "N_InOut_00", "RootPane"})) return;
    const auto flags = read<uint32_t>(pane + 0x58);
    const auto alpha = uint8_t(flags >> 16);
    if (!(flags & 1) || !alpha) return;
    const auto bounds = name == "W_Base_00" ? authored_bounds(pane, flags >> 24) : solved_bounds(pane);
    if (!bounds || (*bounds)[1] < .88f) return;
    const auto value = name.starts_with("T_") ? read_text(pane, *bounds) : Text{};
    std::lock_guard lock(mutex);
    auto& footer = footers[frame % footers.size()];
    if (footer.frame > frame) return;
    if (footer.frame != frame) footer = Footer{.frame = frame};
    auto& control = footer.controls[size_t(label.back() - '0')];
    if (name == "W_Base_00") {
        control.background = bounds;
        control.alpha = alpha;
    } else if (name == "T_Icon_00" && value.size == 1) {
        control.icon = bounds;
        control.code = value.units[0];
    } else if (name == "T_Text_02") control.text = value;
}

inline void observe(U frame, U pane, std::string_view name, U module_base) {
    if (name == "N_Filter_01" && ancestor(pane, {"N_InOut_00", "RootPane"}))
        camera_module.store(module_base, std::memory_order_relaxed);
    if (name == "W_Base_00" || name == "T_Icon_00" || name == "T_Text_02") observe_footer(frame, pane, name);
    const bool border = name.starts_with("P_PhotoFrame_") || name.starts_with("P_KuroObi_");
    const bool panel = name == "W_FilterBase_00" || name == "W_FilterBase_01";
    const bool finder = name == "W_Finder_00";
    constexpr std::array captions{"T_ZL_00", "T_ZR_00", "T_L_00", "T_R_00", "T_A_00", "T_X_00", "T_Y_00",
        "T_Minus_00", "T_Juji_00", "T_LStick_00", "T_RStick_00", "T_Side_00", "T_Up_00", "T_Down_00"};
    const bool text = name.starts_with("T_Filter_") || name.starts_with("T_Frame_") ||
                      std::ranges::find(captions, name) != captions.end();
    constexpr std::array images{"P_FilterIcon_00", "P_FilterIcon_01", "P_FrameIcon_00", "P_FrameIcon_01",
        "P_ZR_00", "P_R_00", "P_Looking_02", "P_A_00", "P_Minus_00", "P_Juji_00", "P_LStick_00", "P_Side_00",
        "P_RStick_00", "P_ZoomGauge_00", "P_HeightGauge_00", "P_IconZoomIn_00", "P_IconZoomOut_00"};
    const bool indicator = name.starts_with("P_Gauge_");
    const bool image = indicator || name.starts_with("P_KeyBase_") || name.starts_with("P_Finder_") ||
                       name.starts_with("P_PlayerOffStep_") || std::ranges::find(images, name) != images.end();
    if (!border && !panel && !finder && !text && !image) return;
    const auto flags = read<uint32_t>(pane + 0x58);
    const auto alpha = uint8_t(flags >> 16);
    if (!(flags & 1) || !alpha) return;
    const auto root = guide_root(pane, border);
    if (!root || read<std::array<float, 2>>(root + 0x50) != std::array{1920.f, 1080.f}) return;
    const auto rect = authored_bounds(pane, flags >> 24);
    if (!rect) return;
    std::lock_guard lock(mutex);
    auto& guide = guides[frame % guides.size()];
    if (guide.frame > frame) return;
    if (guide.frame != frame) guide = Guide{.frame = frame, .root = root};
    if (guide.root != root) return;
    if (text) {
        const auto value = read_text(pane, *rect);
        if (!value.size || guide.label_count == guide.labels.size()) return;
        const auto role = name.starts_with("T_Filter_") ? LabelRole::filter :
                          name.starts_with("T_Frame_") ? LabelRole::frame : LabelRole::button;
        guide.labels[guide.label_count++] = {value, alpha, role, name.ends_with("_01")};
        return;
    }
    if (guide.picture_count == guide.artwork.size()) return;
    if (panel || finder) {
        const Bounds cream{.964f, .969f, .886f, alpha / 255.f};
        const auto layer = finder ? Layer::finder : name.ends_with("_01") ? Layer::frame_plate : Layer::filter_plate;
        guide.artwork[guide.picture_count++] = {*rect, cream, {}, layer};
        painted_frame.store(frame, std::memory_order_relaxed);
        return;
    }
    const auto material = read<U>(pane + 0xd8);
    const auto cell = bound_art(material);
    if (!cell) return;
    const auto layer = border ? Layer::border : indicator ? Layer::indicator :
                       name.ends_with("Gauge_00") ? Layer::gauge : Layer::picture;
    // The authored black swatch picks the low end of the frame pane's color ramp.
    const auto color = tint(material + (border ? 8 : 0xc), alpha);
    guide.artwork[guide.picture_count++] = {*rect, color, border ? atlas::white : *cell, layer};
    painted_frame.store(frame, std::memory_order_relaxed);
}

inline uint64_t key(std::u16string_view text) {
    if (text.empty()) return 0;
    uint64_t hash = 14695981039346656037ull;
    for (const auto c : text) hash = (hash ^ c) * 1099511628211ull;
    return hash;
}

inline void append(U frame, std::vector<NativeSceneLiveSprite>& sprites) {
    // The Camera manager still owns the selector while the shutter hides its layout.
    const auto module_base = camera_module.load(std::memory_order_relaxed);
    const auto slot = module_base ? read<U>(module_base + 0x4ab7ff8) : 0;
    const auto manager = slot && slot == module_base + 0x55b6f18 ? read<U>(slot) : 0;
    constexpr uint32_t composing = 3, shutter_exposing = 7;
    const auto state = manager ? read<uint32_t>(manager + 0x588) : 0;
    if (state == composing || state == shutter_exposing) {
        const auto preset = read<uint32_t>(manager + 0x5d0);
        const auto marker = native_scene::camera_filter_atlas::marker_base + preset;
        if (preset <= native_scene::camera_filter_atlas::recipes.size() && native_scene::camera_filter_atlas::is_marker(marker))
            sprites.push_back({marker, {0, 0, 1, 1}, {0, 0, 1, 1}, {1, 1, 1, 1}});
    }
    if (painted_frame.load(std::memory_order_relaxed) != frame) return;
    Guide guide;
    Footer footer;
    {
        std::lock_guard lock(mutex);
        guide = guides[frame % guides.size()];
        footer = footers[frame % footers.size()];
    }
    if (guide.frame != frame || !guide.picture_count) return;
    constexpr Bounds ink{.45f, .41f, .33f, 1.f}, cream{.964f, .969f, .886f, 1.f};
    const auto put = [&](Bounds rect, Cell cell, Bounds rgba) {
        const Bounds clip{std::max(rect[0], 0.f), std::max(rect[1], 0.f), std::min(rect[2], 1.f), std::min(rect[3], 1.f)};
        if (clip[0] >= clip[2] || clip[1] >= clip[3]) return;
        NativeSceneLiveSprite sprite{atlas::texture, {}, {}, {}};
        const auto uv = atlas::uv(cell);
        for (size_t i = 0; i < clip.size(); ++i) {
            const auto axis = i % 2;
            sprite.rect[i] = clip[i];
            sprite.uv[i] = std::lerp(uv[axis], uv[axis + 2], (clip[i] - rect[axis]) / (rect[axis + 2] - rect[axis]));
            sprite.rgba[i] = rgba[i];
        }
        sprites.push_back(sprite);
    };
    const auto plate = [&](Bounds r, const Bounds& color) {
        const auto width = std::min((r[2] - r[0]) * .45f, (r[3] - r[1]) * (26.f / 72.f) * (1080.f / 1920.f));
        const Cell center{atlas::label_left.x + atlas::label_left.width - 1, atlas::label_left.y, 1, atlas::label_left.height};
        put({r[0], r[1], r[0] + width, r[3]}, atlas::label_left, color);
        put({r[0] + width, r[1], r[2] - width, r[3]}, center, color);
        put({r[2] - width, r[1], r[2], r[3]}, atlas::label_right, color);
    };
    const auto button = [&](char16_t glyph, Bounds rect, Bounds color) {
        const auto entry = std::ranges::find(atlas::buttons, glyph);
        if (entry != atlas::buttons.end()) put(rect, atlas::button(unsigned(entry - atlas::buttons.begin())), color);
    };
    const auto text = [&](const Text& line, Bounds color, bool align_left) {
        const auto& r = line.bounds;
        const auto size = std::clamp((r[3] - r[1]) * 15.f, .5f, 1.f);
        float length = 0.f;
        for (const auto character : line.view()) length += native_dialogue::find_glyph(character).box[4] * size;
        const auto left = align_left ? (r[0] + r[2]) * 640.f : (r[0] + r[2]) * 640.f - length * .5f;
        const auto baseline = (r[1] + r[3]) * 360.f + 10.f * size;
        const auto first = sprites.size();
        native_dialogue::label_sprites(sprites, line.view(), left, left + length + 1.f, baseline, color, size);
        sprites.erase(std::remove_if(sprites.begin() + first, sprites.end(), [](const auto& glyph) {
            return !std::ranges::all_of(glyph.rect, [](float v) { return v >= 0.f && v <= 1.f; });
        }), sprites.end());
    };

    const auto begin = sprites.size();
    int zoom = -1;
    unsigned borders = 0;
    const auto labels = std::span(guide.labels).first(guide.label_count);
    const auto alternate = [&](LabelRole role) {
        return std::ranges::any_of(labels, [role](const Label& label) { return label.role == role && label.alternate; });
    };
    constexpr std::array layers{Layer::border, Layer::finder, Layer::filter_plate, Layer::frame_plate,
                                Layer::gauge, Layer::picture, Layer::indicator};
    for (const auto layer : layers) {
        for (const auto& op : std::span(guide.artwork).first(guide.picture_count)) {
            if (op.layer != layer) continue;
            const auto& r = op.rect;
            if (layer == Layer::filter_plate || layer == Layer::frame_plate) {
                const auto role = layer == Layer::filter_plate ? LabelRole::filter : LabelRole::frame;
                plate(r, alternate(role) ? Bounds{.55f, .49f, .42f, op.tint[3]} : op.tint);
            } else if (layer == Layer::finder) {
                const auto w = (r[2] - r[0]) * (64.f / 674.f), h = (r[3] - r[1]) * (64.f / 396.f);
                for (unsigned i = 0; i < atlas::corners.size(); ++i) {
                    const auto x = i & 1 ? r[2] - w : r[0];
                    const auto y = i & 2 ? r[3] - h : r[1];
                    put({x, y, x + w, y + h}, atlas::corners[i], op.tint);
                }
            } else put(r, op.art, op.tint);
            if (layer == Layer::border) ++borders;
            if (layer == Layer::indicator && r[0] > .8f) zoom = int(std::lround((r[1] + r[3]) * 540.f));
        }
    }
    uint64_t filter_name{}, frame_name{};
    for (const auto& label : labels) {
        const auto alpha = label.alpha / 255.f;
        if (label.role == LabelRole::button) {
            if (label.value.size == 1) button(label.value.units[0], label.value.bounds, {1, 1, .92f, alpha});
        } else {
            auto color = label.alternate ? cream : ink;
            color[3] = alpha;
            text(label.value, color, false);
            (label.role == LabelRole::filter ? filter_name : frame_name) = key(label.value.view());
        }
    }

    unsigned prompts = 0;
    if (footer.frame == frame && guide.label_count) {
        for (const auto& item : footer.controls) {
            if (!item.background || !item.icon || !item.text.size || !item.alpha) continue;
            const auto alpha = item.alpha / 255.f;
            const bool primary = item.code == u'\ue0ef';
            auto base = primary ? Bounds{.51f, .79f, .73f, 1.f} : cream;
            base[3] = alpha;
            plate(*item.background, base);
            button(item.code, *item.icon, {ink[0], ink[1], ink[2], alpha});
            text(item.text, {ink[0], ink[1], ink[2], alpha}, true);
            ++prompts;
        }
    }

    if (sprites.size() > begin)
        std::fprintf(stderr, "native scene Camera guide frame=%llu sprites=%zu zoom=%d filter=%llx frame_style=%llx borders=%u prompts=%u\n",
                     static_cast<unsigned long long>(frame), sprites.size() - begin, zoom,
                     static_cast<unsigned long long>(filter_name), static_cast<unsigned long long>(frame_name), borders, prompts);
}

}  // namespace native_camera_guide
