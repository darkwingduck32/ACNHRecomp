#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <span>

namespace native_scene {

inline constexpr uint32_t max_particle_material_motion = 128;

struct ParticleMaterialParameters {
    using Row = std::array<float, 4>;
    Row primary_uv{1.f, 1.f, 0.f, 0.f};
    Row secondary_uv{1.f, 1.f, 0.f, 0.f};
    Row mask_uv{1.f, 1.f, 0.f, 0.f};
    Row opacity{1.f, 0.f, 1.f, 1.f};  // Mask gain, threshold, curve opacity, emitter opacity.
    Row texture_mix{};  // Color blend threshold, mask rotation in radians, U and V noise displacement.
                        // A seasonal leaf uses the first two lanes for palette bias and row.
                        // Underwater cutouts use the first three lanes for their secondary linear color.

    bool operator==(const ParticleMaterialParameters&) const = default;
};

struct ParticleMaterialMotion {
    uint32_t instance;
    ParticleMaterialParameters shading;

    bool operator==(const ParticleMaterialMotion&) const = default;
};

static_assert(sizeof(ParticleMaterialParameters) == 80 && sizeof(ParticleMaterialMotion) == 84);

inline bool valid_particle_material_motion(std::span<const ParticleMaterialMotion> records, size_t instances) {
    if (records.size() > max_particle_material_motion) return false;
    for (size_t i = 0; i < records.size(); ++i) {
        const auto& record = records[i];
        if (record.instance >= instances || (i && records[i - 1].instance >= record.instance)) return false;
        const auto& p = record.shading;
        for (const auto* row : {&p.primary_uv, &p.secondary_uv, &p.mask_uv, &p.opacity, &p.texture_mix})
            if (!std::ranges::all_of(*row, [](float value) { return std::isfinite(value); })) return false;
        if (p.opacity[0] < 0.f || p.opacity[2] < 0.f || p.opacity[3] < 0.f) return false;
    }
    return true;
}

}  // namespace native_scene
