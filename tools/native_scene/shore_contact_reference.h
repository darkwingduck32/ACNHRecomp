#pragma once

#include <cstdint>

namespace native_scene::shore_contact {

// A dynamic asset instance whose Y translation is relative to the current shoreline.
inline constexpr uint32_t anchor_bit = 0x20000000u;
inline constexpr uint32_t water_bit = 0x10000000u;
inline constexpr uint32_t asset_id_limit = water_bit;

inline bool pending(uint32_t mesh) {
    return (mesh & 0xe0000000u) == 0xa0000000u;
}

template<class Instance>
inline void defer(Instance& instance, float x, float z, bool water_only) {
    instance.mesh |= anchor_bit | (water_only ? water_bit : 0u);
    // The contact mesh is planar. Carry its ground point in the unused local Z column.
    instance.model[2] = x;
    instance.model[10] = z;
}

template<class Instance>
inline void apply(Instance& instance, float height) {
    instance.mesh &= ~(anchor_bit | water_bit);
    instance.model[2] = instance.model[10] = 0.f;
    instance.model[7] += height;
}

}  // namespace native_scene::shore_contact
