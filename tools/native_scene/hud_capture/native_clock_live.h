#pragma once

#include "live_render.h"
#include "live_window.h"
#include "native_capture.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace native_hud_live {

using native_capture::Row;
using native_capture::U;
using UV = std::array<float, 4>;
using Rect = std::array<double, 4>;

struct Glyph { unsigned character, width, height; UV uv; };
struct Mask { double width; UV uv; };
struct Weekday { std::string_view label; double width; UV uv; };
#include "live_clock_catalog.h"

inline bool enabled() {
    static const bool value = [] {
        const auto* mode = std::getenv("NX_NATIVE_SCENE_LIVE_CLOCK");
        return mode && std::string_view(mode) == "1";
    }();
    return value;
}

inline bool observing(U id) { return enabled() && native_capture::live::frame_window().contains(id); }

struct ClockFrame {
    U id{};
    bool conflict{};
    std::optional<Row> visibility;
    std::array<std::optional<Row>, 19> panes;
    std::array<std::optional<Row>, 6> texts;
    std::array<std::array<std::optional<Row>, 3>, 6> glyphs;
};

inline std::mutex clock_mutex;
inline std::array<ClockFrame, 4> frames;

inline void publish(const Row& row) {
    if (!observing(row.frame)) return;
    std::lock_guard guard(clock_mutex);
    auto& frame = frames[row.frame % frames.size()];
    if (frame.id > row.frame) return;
    if (frame.id != row.frame) {
        frame = {};
        frame.id = row.frame;
    }
    std::optional<Row>* slot = nullptr;
    if (row.type == 101) slot = &frame.visibility;
    if (row.type == 103 && row.subtype < frame.panes.size()) slot = &frame.panes[row.subtype];
    if (row.subtype >= 5 && row.subtype < 11) {
        if (row.type == 105) slot = &frame.texts[row.subtype - 5];
        if (row.type == 106 && !(row.c % 6) && row.c < 15)
            slot = &frame.glyphs[row.subtype - 5][row.c / 6];
    }
    if (!slot) return;
    if (*slot) frame.conflict |= std::memcmp(&**slot, &row, sizeof(Row)) != 0;
    else *slot = row;
}

inline double number(const Row& row, std::size_t offset) { return std::bit_cast<float>(row.words[offset]); }

inline bool rooted(const Row& row, const Row& root) { return row.b == root.a && row.c == root.c; }

inline bool rectangle(const Row& pane, Rect& rect) {
    const double sx = number(pane, 0), sy = number(pane, 5);
    if (!(sx > 0) || !(sy > 0) || number(pane, 1) != 0 || number(pane, 4) != 0) return false;
    const auto origin = (pane.words[14] >> 24) & 15;
    const unsigned x_origin = origin & 3, y_origin = origin >> 2;
    if (x_origin > 2 || y_origin > 2) return false;
    constexpr std::array left_offsets{-.5, 0., -1.};
    constexpr std::array top_offsets{.5, 0., 1.};
    const double width = number(pane, 12) * sx, height = number(pane, 13) * sy;
    const double left = number(pane, 3) + width * left_offsets[x_origin];
    const double top = number(pane, 7) + height * top_offsets[y_origin];
    rect = {left, top, left + width, top - height};
    return std::ranges::all_of(rect, [](double value) { return std::isfinite(value); }) && width > 0 && height > 0;
}

inline bool append_sprite(std::vector<NativeSceneLiveSprite>& out, Rect box, UV uv, double ox, double oy) {
    const double left = .5 + (ox + box[0]) / 1920, top = .5 - (oy + box[1]) / 1080;
    const double right = .5 + (ox + box[2]) / 1920, bottom = .5 - (oy + box[3]) / 1080;
    if (!std::isfinite(left) || !std::isfinite(top) || !std::isfinite(right) || !std::isfinite(bottom) ||
        !(left < right && top < bottom)) return false;
    const double x0 = std::max(0., left), y0 = std::max(0., top);
    const double x1 = std::min(1., right), y1 = std::min(1., bottom);
    if (!(x0 < x1 && y0 < y1)) return true;
    const double du = (uv[2] - uv[0]) / (right - left), dv = (uv[3] - uv[1]) / (bottom - top);
    NativeSceneLiveSprite sprite{atlas_texture,
        {float(x0), float(y0), float(x1), float(y1)},
        {float(uv[0] + (x0-left)*du), float(uv[1] + (y0-top)*dv),
         float(uv[2] - (right-x1)*du), float(uv[3] - (bottom-y1)*dv)}, {}};
    std::ranges::copy(clock_tint, sprite.rgba);
    out.push_back(sprite);
    return true;
}

inline bool text_matches(const Row& row, std::string_view expected) {
    if (row.words[31] != expected.size() || expected.empty() || expected.size() > 15) return false;
    std::array<char16_t, 15> text{};
    std::memcpy(text.data(), row.words.data() + 23, expected.size() * sizeof(char16_t));
    return std::equal(expected.begin(), expected.end(), text.begin());
}

inline bool append_text(std::vector<NativeSceneLiveSprite>& out, const Row& text, std::string_view expected,
                        const std::array<std::optional<Row>, 3>& runs, std::span<const Glyph> table,
                        double font_size, double ox, double oy) {
    if (number(text, 0) != 1 || number(text, 1) != 0 || number(text, 4) != 0 || number(text, 5) != -1)
        return false;
    const double anchor_x = number(text, 3), anchor_y = number(text, 7);
    for (std::size_t i = 0; i < expected.size(); ++i) {
        const auto& run = runs[i / 6];
        if (!run || run->a != text.a || run->f != text.f || run->e != expected.size()) return false;
        const auto glyph = std::ranges::find(table, static_cast<unsigned>(expected[i]), &Glyph::character);
        if (glyph == table.end()) return false;
        const std::size_t field = 4 * (i % 6);
        const double size_x = number(*run, 24), size_y = number(*run, 25);
        const double scale = size_x / font_size;
        if (!(scale > 0 && scale <= 2) || !(std::abs(size_y - size_x * 31 / 24) < 0.001)) return false;
        const double box_width = number(*run, field), box_height = number(*run, field + 1);
        const double w = std::min(box_width, glyph->width * scale), h = std::min(box_height, glyph->height * scale);
        const double left = anchor_x + number(*run, field + 2) + (box_width - w) / 2;
        // Preserve the copied font's ink aspect inside the game's padded glyph box.
        const double inset = std::clamp(box_height - h, 0., 2 * scale);
        const double bottom = anchor_y - number(*run, field + 3) - box_height + inset;
        if (!append_sprite(out, {left, bottom + h, left + w, bottom}, glyph->uv, ox, oy)) return false;
    }
    return true;
}

inline std::optional<std::vector<NativeSceneLiveSprite>> compose(U id) {
    if (!observing(id)) return std::nullopt;
    ClockFrame frame;
    {
        std::lock_guard guard(clock_mutex);
        frame = frames[id % frames.size()];
    }
    if (frame.id != id || frame.conflict || !frame.visibility) return std::nullopt;
    const auto& state = *frame.visibility;
    for (const auto role : {0, 1, 2})
        if (!frame.panes[role]) return std::nullopt;
    const auto& root = *frame.panes[0];
    const auto& plate = *frame.panes[1];
    const auto& shadow = *frame.panes[2];
    if (!rooted(plate, root) || !rooted(shadow, root)) return std::nullopt;
    const auto plate_alpha = (plate.words[14] >> 16) & 255;
    const auto shadow_alpha = (shadow.words[14] >> 16) & 255;
    std::vector<NativeSceneLiveSprite> result;
    if (!state.words[2] && !plate_alpha && !shadow_alpha) return result;
    if (state.e != 4 || state.f != 3 || state.words[2] != 1 || plate_alpha != 255 ||
        number(plate, 12) != 600 || number(plate, 13) != 300 || number(plate, 0) != 1 || number(plate, 5) != 1 ||
        number(plate, 1) != 0 || number(plate, 4) != 0) return std::nullopt;

    using namespace std::chrono;
    const auto date = state.words[0];
    const auto time = state.words[1];
    const auto hour = time & 255, minute = (time >> 8) & 255;
    const auto calendar = year{int(date & 65535)} / month{(date >> 16) & 255} / day{date >> 24};
    if (!calendar.ok() || hour >= 24 || minute >= 60) return std::nullopt;
    const auto& week = weekday_masks[weekday{sys_days{calendar}}.iso_encoding() - 1];
    const auto hour_text = std::to_string(hour % 12 ? hour % 12 : 12);
    const std::array<char, 2> minute_text{char('0' + minute / 10), char('0' + minute % 10)};
    const auto day_text = std::to_string(unsigned(calendar.day()));
    const std::array<std::string_view, 6> expected{hour_text, {minute_text.data(), minute_text.size()}, meridiem_labels[hour / 12],
        month_labels[unsigned(calendar.month()) - 1], day_text, week.label};
    const double ox = number(plate, 3), oy = number(plate, 7);
    result.reserve(32);
    for (std::size_t i = 0; i < frame.texts.size(); ++i) {
        const auto& text = frame.texts[i];
        if (!text || !rooted(*text, root) || !text_matches(*text, expected[i])) return std::nullopt;
        if (i < 5 && !append_text(result, *text, expected[i], frame.glyphs[i],
                i < 2 ? std::span<const Glyph>{large_glyphs} : std::span<const Glyph>{small_glyphs}, i < 2 ? 96 : 48, ox, oy))
            return std::nullopt;
    }
    for (const auto role : {12, 13, 14, 16, 17})
        if (!frame.panes[role] || !rooted(*frame.panes[role], root)) return std::nullopt;
    Rect box{};
    if (!rectangle(*frame.panes[16], box) || !append_sprite(result, box, colon.uv, ox, oy) ||
        !rectangle(*frame.panes[17], box) || !append_sprite(result, box, colon_lower.uv, ox, oy)) return std::nullopt;
    if (!rectangle(*frame.panes[14], box)) return std::nullopt;
    const auto [left, top, right, bottom] = box;
    if (!append_sprite(result, {left, top, left+line.width, bottom}, line.uv, ox, oy) ||
        !append_sprite(result, {left+line.width, top, right-line.width, bottom}, line_center.uv, ox, oy) ||
        !append_sprite(result, {right-line.width, top, right, bottom}, line_right.uv, ox, oy)) return std::nullopt;
    const auto& badge = *frame.panes[12];
    if (std::abs(number(badge, 12) - week.width) > 1 || number(badge, 13) != 60 ||
        number(badge, 12) != number(*frame.panes[13], 12) || !rectangle(badge, box) ||
        !append_sprite(result, box, week.uv, ox, oy)) return std::nullopt;
    return result;
}

}  // namespace native_hud_live
