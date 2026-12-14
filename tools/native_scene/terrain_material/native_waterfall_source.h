#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>

namespace native_waterfall {

// FieldUnitModelMgr evaluates one pair per field texture transform at scene
// +0x66c. The stock waterfall consumes SRT0 and SRT1 from User0[69].zw and [70].xy.
template<class Reader>
inline std::optional<std::array<float, 4>> read_flow(uint64_t scene, const Reader& read) {
    std::array<float, 4> flow{};
    if (!scene || !read(flow.data(), scene + 0x66c, sizeof(flow)) ||
        !std::ranges::all_of(flow, [](float component) { return std::isfinite(component); }))
        return std::nullopt;
    return flow;
}

}  // namespace native_waterfall
