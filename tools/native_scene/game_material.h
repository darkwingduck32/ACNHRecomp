#pragma once

#include "snapshot.h"

namespace native_scene {

// The opacity map defines the output grid used for the authored alpha test.
Texture apply_opacity(Texture color, const Texture& opacity);
Texture tint_opacity(const Texture& opacity, const std::array<float, 3>& tint);

Texture bake_resident_expression(Texture albedo, const Texture& mix, const std::array<float, 3>& skin,
                                 const std::optional<std::array<float, 3>>& iris);
Texture tint_resident_skin(Texture albedo, const std::array<float, 3>& skin);

}  // namespace native_scene
