#pragma once

#include "native_capture.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace native_flower_contact {

inline void apply_scale(native_capture::U slot, std::array<float, 12>& affine) {
    // PlantStep and PlantNet publish the active scale slot before the field model is placed.
    const auto index = nx::ld<int8_t>(slot + 0x11a);
    if (index < 0) return;
    constexpr auto table = nx::kModuleBase + 0x4fd8988;
    const auto active = index < 120 ? index : 0;
    std::array<float, 3> scale{};
    if (!native_capture::read_metadata(scale.data(), table + active * 0x28 + 0x10, sizeof(scale)) ||
        !std::ranges::all_of(scale, [](float value) { return std::isfinite(value) && value >= 0.f && value <= 8.f; }))
        return;
    // The stock model builder applies the local scale to columns, keeping the world anchor fixed.
    for (size_t row = 0; row < 3; ++row)
        for (size_t axis = 0; axis < scale.size(); ++axis)
            affine[row * 4 + axis] *= scale[axis];
}

}  // namespace native_flower_contact
