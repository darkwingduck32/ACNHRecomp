#pragma once

#include "grass_observe.h"

namespace native_grass_edge {
using native_capture::Row;
using native_capture::U;
using native_capture::frame;
using native_capture::read_metadata;
using native_capture::sink;

inline constexpr U author_site = 0x153e23c;
inline constexpr U pack_site = 0x152e9b4;
inline constexpr U pass_site = 0x39052e0;
inline constexpr uint32_t row_kind = 111;

template<class Reader>
inline std::optional<float> ratio(U scene, const Reader& read) {
    float value = 0;
    if (!scene || !read(&value, scene + 0x39c, sizeof(value)) || !(value >= 0 && value <= 1))
        return std::nullopt;
    return value;
}

template<uint32_t Role, U Site>
inline void capture(U scene, U base, U witness = 0, U destination = 0) {
    const U id = frame();
    if (!sink().range(id) || scene != native_grass::outdoor_scene(base, read_metadata)) return;
    const auto value = ratio(scene, read_metadata);
    static std::atomic<unsigned> seen{};
    if (!value || !grass_observe::once_in_window(id, seen)) return;
    Row row{row_kind, Role, id, scene, Site, witness, destination};
    std::memcpy(row.words.data(), &*value, sizeof(float));
    sink().add(row);
}

inline void pack(U scene, U base, U allocation, U destination, U source, U bytes) {
    uint32_t authored = 0, pack_word = 0;
    if (!sink().range(frame()) || !allocation || destination != allocation + 0x140 || bytes != 4 ||
        !read_metadata(&authored, scene + 0x39c, sizeof(authored)) ||
        !read_metadata(&pack_word, source, sizeof(pack_word)) || authored != pack_word)
        return;
    capture<1, pack_site>(scene, base, allocation, destination);
}

inline void before_pass(const nx::CPU& cpu, U base) {
    if (cpu.x[30] != base + 0x386d430 || cpu.x[2] != 0 || !sink().range(frame())) return;
    capture<2, pass_site>(native_grass::outdoor_scene(base, read_metadata), base);
}
}
