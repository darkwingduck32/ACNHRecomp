#pragma once

#include "grass_scene.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace grass_observe {

using native_capture::Row;
using native_capture::U;
using native_capture::frame;
using native_capture::read_metadata;
using native_capture::sink;

inline constexpr uint32_t row_kind = 82;

struct GrassSceneInputs {
    float calendar_coordinate;
    std::array<float, 12> projected_rows;
    std::array<float, 6> uv_scroll;
    std::array<float, 4> field_wave;
};

inline std::optional<GrassSceneInputs> read_scene(U scene) {
    GrassSceneInputs data{};
    const auto projection = native_grass::read_projection(scene, read_metadata);
    if (!projection || !read_metadata(data.projected_rows.data() + 8, scene + 0x4e0, sizeof(float) * 4) ||
        !read_metadata(data.uv_scroll.data(), scene + 0x66c, sizeof data.uv_scroll) ||
        !read_metadata(data.field_wave.data(), scene + 0x504, sizeof data.field_wave))
        return std::nullopt;
    data.calendar_coordinate = projection->season;
    std::copy(projection->rows.begin(), projection->rows.end(), data.projected_rows.begin());
    const auto finite = [](const auto& values) {
        for (float value : values)
            if (!std::isfinite(value)) return false;
        return true;
    };
    if (!finite(data.projected_rows) || !finite(data.uv_scroll) || !finite(data.field_wave))
        return std::nullopt;
    return data;
}

inline bool once_in_window(U now, std::atomic<unsigned>& seen) {
    const auto start = sink().start;
    if (!sink().range(now) || start < 2 || now < start - 1 || now - (start - 1) >= 3) return false;
    const unsigned bit = 1u << unsigned(now - (start - 1));
    return (seen.fetch_or(bit, std::memory_order_relaxed) & bit) == 0;
}

inline void record(U frame_id, uint32_t subtype, U scene, U site, const GrassSceneInputs& data) {
    Row row{row_kind, subtype, frame_id, scene, site, GetCurrentThreadId()};
    std::memcpy(row.words.data(), &data.calendar_coordinate, sizeof(float));
    std::memcpy(row.words.data() + 1, data.projected_rows.data(), sizeof data.projected_rows);
    std::memcpy(row.words.data() + 13, data.uv_scroll.data(), sizeof data.uv_scroll);
    std::memcpy(row.words.data() + 19, data.field_wave.data(), sizeof data.field_wave);
    sink().add(row);
}

template<uint32_t Kind, U Site>
inline void authored(U scene, U base) {
    static std::atomic<unsigned> seen{0};
    const U now = frame();
    if (!sink().range(now) || scene != native_grass::outdoor_scene(base, read_metadata)) return;
    const auto data = read_scene(scene);
    if (data && once_in_window(now, seen)) record(now, Kind, scene, Site, *data);
}

inline void before_pass(const nx::CPU& cpu, U base) {
    if (cpu.x[30] != base + 0x386d430 || cpu.x[2] != 0 || !sink().range(frame())) return;
    authored<0, 0x39052e0>(native_grass::outdoor_scene(base, read_metadata), base);
}

}  // namespace grass_observe
