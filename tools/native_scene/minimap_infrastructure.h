#ifndef NATIVE_SCENE_MINIMAP_INFRASTRUCTURE_H
#define NATIVE_SCENE_MINIMAP_INFRASTRUCTURE_H

#include <array>
#include <cstdint>

namespace native_scene::minimap {

enum class Structure : uint32_t { empty, plaza, incline, incline_frame, bridge, bridge_frame };

struct Decoration {
    Structure structure{};
    std::array<float, 2> size{}, center{};
    std::array<float, 4> transform{};
    float opacity{};
    bool operator==(const Decoration&) const = default;
};

// One plaza and up to ten bridges and ten inclines, each with an optional frame.
using Infrastructure = std::array<Decoration, 41>;
static_assert(sizeof(Decoration) == 40);

}  // namespace native_scene::minimap

#endif
