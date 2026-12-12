#pragma once
#include "native_capture.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <string_view>

namespace native_foreground {
using native_capture::U;
using Affine = std::array<float, 12>;

inline bool rigid(const Affine& m) {
    if (!std::all_of(m.begin(), m.end(), [](float v) { return std::isfinite(v); })) return false;
    const auto norm = [&](size_t i) {
        return double(m[i]) * m[i] + double(m[i+1]) * m[i+1] + double(m[i+2]) * m[i+2];
    };
    const auto approximate = [](double a, double b) {
        return std::abs(a - b) <= 1e-5 * (std::max)(std::abs(a), std::abs(b));
    };
    const double sq = norm(0);
    const double determinant = m[0]*(double(m[5])*m[10] - double(m[6])*m[9])
                             - m[1]*(double(m[4])*m[10] - double(m[6])*m[8])
                             + m[2]*(double(m[4])*m[9] - double(m[5])*m[8]);
    return sq > 0 && approximate(norm(4), sq) && approximate(norm(8), sq) &&
           approximate(determinant, sq * std::sqrt(sq));
}

struct Pool {
    U owner{}, pool{};
    uint32_t count{}, used{};
};

inline constexpr uint32_t capacity = 1000;

inline Pool open(U owner, U stack) {
    if (!owner || !stack) return {};
    const U pool = nx::ld<U>(stack + 0x318);
    if (!pool) return {};
    const auto count = nx::ld<uint32_t>(owner + 0x24f78);
    const auto used = nx::ld<uint32_t>(pool + 0x46790);
    if (count > capacity || used > capacity) return {};
    return {owner, pool, count, used};
}

struct Registered {
    U record, slot;
    uint16_t id;
    uint32_t index, state;
};

inline bool winter_plants_enabled() {
    static const bool enabled = [] {
        const auto* foreground = std::getenv("NX_NATIVE_SCENE_LIVE_FOREGROUND");
        const auto* registry = std::getenv("NX_NATIVE_SCENE_FURNITURE");
        return foreground && std::string_view(foreground) == "1" && registry && std::string_view(registry) == "1";
    }();
    return enabled;
}

inline std::array<char, 33> winter_plant(U slot) {
    std::array<char, 33> name{};
    native_capture::copy(name.data(), slot + 0x4c, name.size() - 1);
    const std::string_view model(name.data());
    if (!model.ends_with("Snow") || (!model.starts_with("PltTree") && !model.starts_with("PltBush"))) name[0] = '\0';
    return name;
}

template<class Filter, class Visit>
inline void visit(const Pool& pool, Filter include, Visit visit_registered, uint16_t status = 8) {
    for (uint32_t i = 0; i < pool.count; ++i) {
        const U record = pool.owner + 0x278 + 0x78 * i;
        const auto id = nx::ld<uint16_t>(record);
        if (!include(id) || nx::ld<uint32_t>(record + 0x60) != 1 ||
            nx::ld<uint16_t>(record + 0x68) != status) continue;
        const auto index = nx::ld<uint32_t>(record + 0x58);
        if (index >= pool.used) continue;
        const U slot = pool.pool + 0x278 + 0x120 * index;
        const auto state = nx::ld<uint32_t>(slot + 0xfc);
        if (state == 4 || nx::ld<uint16_t>(slot) != id ||
            nx::ld<U>(slot + 0xb0) != nx::ld<U>(record + 0x18)) continue;
        visit_registered(Registered{record, slot, id, index, state});
    }
}
}
