#pragma once

#include "../sky_parameters.h"
#include "outdoor_sky_environment.h"
#include "park_probe_sky.h"
#include "park_probe_surface_source.h"
#include "park_sky_atmosphere.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace native_sky_source {

struct SceneState {
    native_scene::SkyScatterParameters scatter;
    float lookup_tilt;
    float environment_mix;
    std::array<float, 3> tint;
};

// The ACNH 3.0.3 SkyScatter update writes atmosphere parameters at
// main+0x155bb08..0x155bb50 and lookup tilt at main+0x155bb68.
// SceneEnvMgr writes the evaluated sky direction at main+0x153e134..0x153e144.
// The common scene packer copies these fields to the SkyScatter fragment c3
// block and ParkVR vertex User0 block without changing their values.
template<class Reader>
inline std::optional<SceneState> read(uint64_t scene, const Reader& read_guest) {
    struct Fields {
        std::array<float, 4> atmosphere;
        float lookup_tilt;
        float environment_mix;
        std::array<float, 3> tint;
        std::byte intervening_fields[0x0c];
        std::array<float, 3> sun_direction;
    };
    static_assert(offsetof(Fields, sun_direction) == 0x30);

    Fields evaluated{};
    if (!scene || !read_guest(&evaluated, scene + 0x2e8, sizeof(evaluated))) return std::nullopt;

    const auto& sun = evaluated.sun_direction;
    const SceneState result{{evaluated.atmosphere, {sun[0], sun[1], sun[2], 0.f}},
                            evaluated.lookup_tilt, evaluated.environment_mix, evaluated.tint};
    if (!native_scene::valid_sky_scatter(result.scatter) || !std::isfinite(result.lookup_tilt)) return std::nullopt;
    return result;
}

template<class Reader>
inline std::optional<native_scene::ParkSkyAtmosphere> read_park_sky_atmosphere(uint64_t base, uint64_t scene,
                                                                             const Reader& read_guest) {
    const auto state = read(scene, read_guest);
    const auto env = read_park_sky_environment(base, scene, read_guest);
    if (!state || !env) return std::nullopt;

    const auto& [red, green, blue] = state->tint;
    const auto& [x, y, z] = env->direction;
    const native_scene::ParkSkyAtmosphere sky{
        state->scatter,
        {red, green, blue, 0.f},
        {state->lookup_tilt, env->horizon[1], state->environment_mix, 0.f},
        env->light,
        {x, y, z, 0.f},
        env->lobes,
        {env->mie_lobe, env->visibility[1], env->transition[1], 0.f},
        {env->transition[0], env->horizon[2], env->horizon[3], 0.f},
    };
    return native_scene::valid_park_sky_atmosphere(sky) ? std::optional{sky} : std::nullopt;
}

// ACNH 3.0.3 packs the evaluated probe eye and material gain in Common[16],
// the sky-only scatter gain in Common[17].y, and the scatter origin in Common[80].xyz.
// Sample these inputs at the same outdoor frame seal as ParkSkyAtmosphere.
template<class Reader>
inline std::optional<native_scene::ParkProbeSkyState> read_park_probe_sky(uint64_t scene, const Reader& read_guest) {
    std::array<float, 4> position_gain{};
    native_scene::ParkProbeSkyState probe{};
    if (!scene || !read_guest(position_gain.data(), scene + 0x360, sizeof(position_gain)) ||
        !read_guest(&probe.sky_scatter_gain, scene + 0x374, sizeof(probe.sky_scatter_gain)) ||
        !read_guest(probe.scatter_origin.data(), scene + 0x6f8, sizeof(probe.scatter_origin)))
        return std::nullopt;
    probe.eye = {position_gain[0], position_gain[1], position_gain[2]};
    probe.material_probe_gain = position_gain[3];
    return native_scene::valid_park_probe_sky(probe) ? std::optional{probe} : std::nullopt;
}

} // namespace native_sky_source
