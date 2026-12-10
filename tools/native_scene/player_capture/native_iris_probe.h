#pragma once
#include "native_capture.h"

namespace native_iris_probe {
using native_capture::U;
using native_capture::Row;
using native_capture::read_metadata;

struct Preset {
    U actor = 0;
    uint32_t generation = 0;
    uint8_t selector = 0;
    std::array<float, 4> rgba{};
};
inline std::mutex iris_lock;
inline Preset last;

inline void remember(U component, U values, U base, bool live = false) {
    if ((!live && !native_capture::sink().path) || !component) return;
    Preset found;
    U type = 0, bound_component = 0;
    if (!read_metadata(&found.actor, component + 0x48, sizeof(found.actor)) || !found.actor ||
        !read_metadata(&type, found.actor, sizeof(type)) || type != base + 0x497f520 ||
        !read_metadata(&bound_component, found.actor + 0x60, sizeof(bound_component)) ||
        bound_component != component ||
        !read_metadata(&found.generation, found.actor + 0x230, sizeof(found.generation)) ||
        !found.generation || !read_metadata(&found.selector, component + 0xc1ab, 1) ||
        !read_metadata(found.rgba.data(), values, sizeof(found.rgba))) return;
    std::lock_guard guard(iris_lock);
    last = found;
}

inline void invalidate(U actor, bool live = false) {
    if (!live && !native_capture::sink().path) return;
    std::lock_guard guard(iris_lock);
    if (actor == last.actor) last = {};
}

inline Preset current(U actor, uint32_t generation, U component) {
    uint8_t selector = 0;
    std::lock_guard guard(iris_lock);
    if (!generation || actor != last.actor || generation != last.generation ||
        !read_metadata(&selector, component + 0xc1ab, 1) || selector != last.selector) return {};
    return last;
}

inline void publish(const Row& leaf, U component) {
    const auto preset = current(leaf.a, static_cast<uint32_t>(leaf.f), component);
    if (!preset.actor) return;
    Row row{79, 4, leaf.frame, leaf.a, leaf.b, leaf.c, leaf.d, leaf.e, leaf.f};
    row.words[0] = preset.selector;
    std::memcpy(row.words.data() + 4, preset.rgba.data(), sizeof(preset.rgba));
    native_capture::sink().add_locked(row);
}
}
