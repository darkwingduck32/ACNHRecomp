#pragma once

#include "snapshot.h"

namespace native_scene {

// The opacity map defines the output grid used for the authored alpha test.
Texture apply_opacity(Texture color, const Texture& opacity);
Texture tint_opacity(const Texture& opacity, const std::array<float, 3>& tint);
Texture tint_enclosure_albedo(Texture albedo, const Texture& mask, const std::array<float, 4>& pigment);
Texture pack_garment_opacity(Texture albedo, const Texture& opacity);
Texture tint_hair_albedo(Texture gray, const std::array<float, 3>& tint);
Texture blend_scalp_albedo(Texture albedo, const std::array<float, 3>& primary,
                           const std::array<float, 3>& secondary);
Texture compose_shock_particle(Texture silhouette, Texture watercolor, Texture falloff,
                               const std::array<float, 3>& base, const std::array<float, 3>& highlight);

Texture bake_resident_expression(Texture albedo, const Texture& mix, const std::array<float, 3>& skin,
                                 const std::optional<std::array<float, 3>>& iris);
Texture tint_resident_skin(Texture albedo, const std::array<float, 3>& skin,
                           const std::array<float, 3>& additive = {});
Texture compose_resident_socks(Texture bare, Texture garment);

}  // namespace native_scene
