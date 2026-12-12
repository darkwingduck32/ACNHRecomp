#pragma once

#include "bell_number_layout.h"
#include "native_dialogue.h"

#include <cmath>

namespace native_bell {

using native_dialogue::Glyph;
using native_dialogue::Page;
using native_dialogue::Rect;
using native_dialogue::U;
using native_dialogue::pane_is;
using native_dialogue::read;
using native_dialogue::NativeSceneLiveSpriteList;
#include "live_bell_catalog.h"

struct Pane {
    float scale, x, y, width, height;
    uint8_t alpha;
    bool operator==(const Pane&) const = default;
};

struct Sample {
    U frame{}, root{};
    std::array<std::optional<Pane>, 3> panes;
    std::optional<Page> amount;
    bool conflict{};
};

inline std::mutex bell_mutex;
inline std::array<Sample, 3> bell_samples;

inline bool enabled() {
    static const bool setting = [] {
        const char* value = std::getenv("NX_NATIVE_BELL_LIVE");
        return !value || std::string_view(value) == "1";
    }();
    return setting;
}

inline bool valid_amount(std::u16string_view amount) {
    if (amount.empty() || amount.size() > 11) return false;
    if (amount.front() == u'0') return amount.size() == 1;
    unsigned group = 0, groups = 0, digits = 0;
    for (const auto symbol : amount) {
        if (symbol >= u'0' && symbol <= u'9') {
            ++group;
            ++digits;
        } else if (symbol == u',' && group && group <= 3 && (!groups || group == 3)) {
            ++groups;
            group = 0;
        } else return false;
    }
    return digits <= 9 && (groups ? group == 3 : group != 0);
}

inline void observe(U pane, U base) {
    using namespace std::literals;
    const U frame = native_capture::frame();
    if (!enabled() || !pane || !native_dialogue::observing(frame)) return;
    const U type = read<U>(pane) - base;
    size_t role{};
    if (type == 0x4a88798 && pane_is(pane, "W_BaseL_00")) role = 0;
    else if (type == 0x4a87220 && pane_is(pane, "P_Icon_00")) role = 1;
    else if (type == 0x4a875b8 && pane_is(pane, "T_Num_00")) role = 2;
    else return;
    constexpr std::array path{"N_Pos_01"sv, "N_Align_01"sv, "N_BU_00"sv, "L_Bell_00"sv, "N_InOut_00"sv, "RootPane"sv};
    const U root = native_dialogue::dialogue_root(pane, path);
    if (!root) return;
    const auto flags = read<std::array<uint8_t, 4>>(pane + 0x58);
    if (!(flags[0] & 1) || !flags[2] || flags[3]) return;
    const auto size = read<std::array<float, 2>>(pane + 0x50);
    const auto matrix = read<std::array<float, 12>>(pane + 0x70);
    if (!(size[0] >= 64 && size[0] <= 400 && size[1] >= 55 && size[1] <= 130) ||
        !std::ranges::all_of(matrix, [](float value) { return std::isfinite(value); }))
        return;
    const float scale = std::hypot(matrix[0], matrix[1]);
    if (!(scale > .2f && scale < 2 && matrix[0] > 0 && matrix[1] > 0 &&
          std::abs(matrix[1] / scale - .052335956f) < .001f &&
          std::abs(matrix[4] + matrix[1]) < .001f && std::abs(matrix[5] - matrix[0]) < .001f))
        return;
    const Pane observation{scale, matrix[3], matrix[7], size[0], size[1], flags[2]};
    auto amount = role == 2 ? native_dialogue::read_page(pane) : std::nullopt;
    if (role == 2 && (!amount || !valid_amount({amount->text.data(), amount->size}))) return;
    std::lock_guard guard(bell_mutex);
    if (native_capture::frame() != frame) return;
    auto& sample = bell_samples[frame % bell_samples.size()];
    if (sample.frame != frame) sample = Sample{.frame = frame, .root = root};
    if (sample.root != root || (sample.panes[role] && sample.panes[role] != observation) ||
        (amount && sample.amount && sample.amount != amount)) {
        sample.conflict = true;
        return;
    }
    sample.panes[role] = observation;
    if (amount) sample.amount = std::move(amount);
}

inline void sprite(NativeSceneLiveSpriteList& sprites, const Pane& pane, Rect box, Rect uv) {
    NativeSceneLiveSprite item{bell_texture};
    for (size_t i = 0; i < 4; ++i) {
        item.rect[i] = i % 2 ? .5f + (box[i] - pane.y) / 1080.f : .5f + (box[i] + pane.x) / 1920.f;
        item.uv[i] = uv[i];
        item.rgba[i] = i == 3 ? pane.alpha / 255.f : 1.f;
    }
    for (size_t axis = 0; axis < 2; ++axis) {
        const size_t end = axis + 2;
        const float first = item.rect[axis], last = item.rect[end];
        if (last <= 0 || first >= 1 || first >= last) return;
        const float texels = item.uv[end] - item.uv[axis];
        if (first < 0) {
            item.rect[axis] = 0;
            item.uv[axis] += texels * (-first) / (last - first);
        }
        if (last > 1) {
            item.rect[end] = 1;
            item.uv[end] -= texels * (last - 1) / (last - first);
        }
    }
    sprites.push_back(item);
}

inline void append(U frame, NativeSceneLiveSpriteList& sprites) {
    if (!enabled()) return;
    Sample sample;
    {
        std::lock_guard lock(bell_mutex);
        const auto& current = bell_samples[frame % bell_samples.size()];
        if (current.frame != frame || current.conflict || !current.amount ||
            !std::ranges::all_of(current.panes, [](const auto& pane) { return bool(pane); }))
            return;
        sample = current;
    }
    const auto& [frame_box, icon, number] = sample.panes;
    const float w = frame_box->width * .5f + 5.f;
    const float h = frame_box->height * .5f + 8.f;
    sprite(sprites, *frame_box, {-w * frame_box->scale, -h * frame_box->scale,
                                 w * frame_box->scale, h * frame_box->scale}, {0, 0, 272.f/512, 144.f/384});
    const float radius = 52 * icon->scale;
    sprite(sprites, *icon, {-radius, -radius, radius, radius}, {288.f/512, 0, 392.f/512, 104.f/384});
    auto glyph_for = [](char16_t symbol) {
        const auto index = static_cast<size_t>(symbol == u',' ? 10 : symbol - u'0');
        const auto& glyph = native_scene::bell_number_glyphs[index];
        const auto [x, y] = native_scene::bell_glyph_cell(index);
        constexpr float atlas_width = native_scene::bell_atlas_width, atlas_height = native_scene::bell_atlas_height;
        constexpr float raster_scale = 1.5f;
        return Glyph{symbol, {x / atlas_width, y / atlas_height, (x + glyph.width) / atlas_width,
                              (y + glyph.height) / atlas_height},
                     {0, glyph.top / raster_scale, glyph.width / raster_scale, glyph.height / raster_scale,
                      glyph.width / raster_scale}};
    };
    const std::u16string_view amount(sample.amount->text.data(), sample.amount->size);
    const float scale = number->scale * .80f;
    float advance = 0;
    for (const auto symbol : amount) advance += glyph_for(symbol).box[4] * scale;
    float cursor = -advance / 2;
    for (const auto symbol : amount) {
        const auto glyph = glyph_for(symbol);
        const auto [left, top, width, height, step] = glyph.box;
        const float x = cursor + left * scale, y = (16.f + top) * scale + .052335956f * cursor;
        sprite(sprites, *number, {x, y, x + width * scale, y + height * scale}, glyph.uv);
        cursor += step * scale;
    }
    static const bool trace = std::getenv("NX_BELL_PANE_WITNESS") != nullptr;
    if (trace) std::fprintf(stderr, "native hud bells frame %llu amount %.*ls\n",
                           static_cast<unsigned long long>(frame), int(amount.size()),
                           reinterpret_cast<const wchar_t*>(amount.data()));
}

}  // namespace native_bell
