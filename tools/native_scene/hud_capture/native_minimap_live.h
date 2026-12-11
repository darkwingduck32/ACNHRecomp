#pragma once
#include "native_capture.h"
#include "live_window.h"
#include "minimap_infrastructure.h"

#include <bit>
#include <optional>
#include <string_view>

namespace native_minimap_live {
using native_capture::Row;
using native_capture::U;

enum class Icon : uint32_t {
    player, information_tent, office, airport, museum, market, campsite, tailor, hotel, villager_house, player_house,
};

struct MarkerSprite {
    Icon icon;
    std::array<float, 4> rectangle, color;
};

struct Marker {
    U pane, outer, draw_info;
    MarkerSprite sprite;
};

struct CaptureDecoration {
    U pane, outer, capture;
    native_scene::minimap::Decoration decoration;
};

struct VisibleWindow {
    uint32_t map_pos;
    std::array<float, 4> rectangle;
    std::vector<MarkerSprite> markers;
};

struct Frame {
    U id{};
    std::optional<Row> page;
    std::array<Row, 32> panes{};
    size_t count{};
    std::array<Marker, 32> markers{};
    size_t marker_count{};
    std::array<CaptureDecoration, native_scene::minimap::Infrastructure{}.size()> decorations{};
    size_t decoration_count{};
    bool hide_requested{};
    bool conflict{};
};
inline std::mutex mutex;
inline std::array<Frame, 4> frames;

inline bool enabled() {
    static const bool value = [] {
        const auto* mode = std::getenv("NX_NATIVE_SCENE_LIVE_MINIMAP");
        return mode && std::string_view(mode) == "1";
    }();
    return value;
}

inline bool observing(U id) { return enabled() && native_capture::live::frame_window().contains(id); }

inline void add(Frame& frame, const Row& row) {
    if (row.type == 108) {
        if (row.d == 0x2e27114 && row.subtype == 2) {
            if (frame.page) frame.conflict |= std::memcmp(&*frame.page, &row, sizeof(row)) != 0;
            else frame.page = row;
        }
        // A true transition query schedules state 2; explicit Out paths veto this frame too.
        if ((row.d == 0x2e2729c && row.subtype == 1) || row.subtype == 3) frame.hide_requested = true;
    } else if (row.type == 109) {
        if (frame.count == frame.panes.size()) frame.conflict = true;
        else frame.panes[frame.count++] = row;
    }
}

inline void publish(const Row& row) {
    if (!observing(row.frame)) return;
    std::lock_guard lock(mutex);
    auto& frame = frames[row.frame % frames.size()];
    if (frame.id > row.frame) return;
    if (frame.id != row.frame) {
        frame = {};
        frame.id = row.frame;
    }
    add(frame, row);
}

inline void publish_marker(U id, const Marker& marker) {
    if (!observing(id)) return;
    std::lock_guard lock(mutex);
    auto& frame = frames[id % frames.size()];
    if (frame.id > id) return;
    if (frame.id != id) {
        frame = {};
        frame.id = id;
    }
    for (size_t i = 0; i < frame.marker_count; ++i) {
        auto& previous = frame.markers[i];
        if (previous.pane == marker.pane && previous.draw_info == marker.draw_info) {
            previous = marker;
            return;
        }
    }
    if (frame.marker_count < frame.markers.size()) frame.markers[frame.marker_count++] = marker;
}

inline void publish_decoration(U id, const CaptureDecoration& decoration) {
    if (!observing(id)) return;
    std::lock_guard lock(mutex);
    auto& frame = frames[id % frames.size()];
    if (frame.id > id) return;
    if (frame.id != id) {
        frame = {};
        frame.id = id;
    }
    for (size_t i = 0; i < frame.decoration_count; ++i) {
        if (frame.decorations[i].pane == decoration.pane) {
            frame.decorations[i] = decoration;
            return;
        }
    }
    if (frame.decoration_count < frame.decorations.size())
        frame.decorations[frame.decoration_count++] = decoration;
}

inline native_scene::minimap::Infrastructure infrastructure(U id) {
    std::lock_guard lock(mutex);
    static native_scene::minimap::Infrastructure previous;
    static U published_id{};
    if (id <= published_id || !observing(id)) return previous;
    const auto& frame = frames[id % frames.size()];
    if (frame.id != id || !frame.page || frame.conflict) return previous;
    for (size_t i = 0; i < frame.count; ++i) {
        const auto& row = frame.panes[i];
        if (row.subtype != 4 || !row.b || !row.e) continue;
        native_scene::minimap::Infrastructure result{};
        size_t count = 0;
        for (size_t j = 0; j < frame.decoration_count; ++j) {
            const auto& item = frame.decorations[j];
            if (item.outer == row.b && item.capture == row.e)
                result[count++] = item.decoration;
        }
        if (count) {
            published_id = id;
            previous = result;
            break;
        }
    }
    return previous;
}

inline float number(const Row& pane, size_t index) {
    return std::bit_cast<float>(pane.words[index]);
}

inline bool unit_mapping(const Row& pane) {
    return number(pane, 0) == 1 && number(pane, 1) == 0 && number(pane, 2) == 0 &&
           number(pane, 4) == 0 && number(pane, 5) == 1 && number(pane, 6) == 0;
}

inline std::optional<VisibleWindow> eligible(const Frame& frame) {
    if (!frame.id || !frame.page || frame.conflict || frame.hide_requested) return std::nullopt;
    const auto& page = *frame.page;
    // The immutable preview catalog supports the observed MapPos 0 idle endpoint.
    if (page.frame != frame.id || !page.a || !page.b || !page.c || !page.e ||
        page.words[0] != 0 || page.words[1] > frame.id ||
        page.words[2] != 3 || page.words[3] != 4) return std::nullopt;
    const Row* window = nullptr;
    for (size_t i = 0; i < frame.count; ++i) {
        const Row& row = frame.panes[i];
        if (row.subtype != 0) continue;
        if (window && std::memcmp(window, &row, sizeof(row)) != 0) return std::nullopt;
        window = &row;
    }
    if (!window || !window->b || !window->c || !window->e || !window->f) return std::nullopt;
    std::array<const Row*, 5> panes{};
    for (size_t i = 0; i < frame.count; ++i) {
        const Row& row = frame.panes[i];
        if (row.b != window->b || row.c != window->c || row.f != window->f) continue;
        if (row.subtype >= panes.size() || row.frame != frame.id || row.d != 0x27d6e8 ||
            !row.a || !row.e || !(row.words[14] & 1) || ((row.words[14] >> 16) & 255) != 255)
            return std::nullopt;
        auto& pane = panes[row.subtype];
        if (pane && std::memcmp(pane, &row, sizeof(row)) != 0) return std::nullopt;
        pane = &row;
    }
    for (auto pane : panes) if (!pane || !unit_mapping(*pane)) return std::nullopt;
    if (panes[1]->e != window->e || panes[2]->a != window->b || panes[2]->e != window->f ||
        number(*window, 3) != 936 || number(*window, 7) != -358 ||
        number(*window, 12) != 380 || number(*window, 13) != 320 || (window->words[14] >> 24) != 2 ||
        number(*panes[1], 3) != 746 || number(*panes[1], 7) != -353 ||
        number(*panes[2], 3) != 746 || number(*panes[2], 7) != -353 ||
        number(*panes[3], 3) != 746 || number(*panes[3], 7) != -353 ||
        number(*panes[3], 12) != 354 || number(*panes[3], 13) != 290 ||
        number(*panes[4], 12) != 380 || number(*panes[4], 13) != 380) return std::nullopt;
    VisibleWindow result{0, {0.5f + 556.f / 1920, 0.5f + 198.f / 1080,
                             0.5f + 936.f / 1920, 0.5f + 518.f / 1080}, {}};
    result.markers.reserve(frame.marker_count);
    for (size_t i = 0; i < frame.marker_count; ++i) {
        const auto& marker = frame.markers[i];
        if (marker.outer == window->b && marker.draw_info == window->c)
            result.markers.push_back(marker.sprite);
    }
    return result;
}

inline std::optional<VisibleWindow> window(U id) {
    if (!observing(id)) return std::nullopt;
    std::lock_guard lock(mutex);
    const auto& frame = frames[id % frames.size()];
    return frame.id == id ? eligible(frame) : std::nullopt;
}
}
