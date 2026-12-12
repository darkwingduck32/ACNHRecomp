#pragma once

#include "../sky_parameters.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace native_sky_source {

struct SceneState {
    native_scene::SkyScatterParameters scatter;
    float lookup_tilt;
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
        std::byte intervening_fields[0x1c];
        std::array<float, 3> sun_direction;
    };
    static_assert(offsetof(Fields, sun_direction) == 0x30);

    Fields evaluated{};
    if (!scene || !read_guest(&evaluated, scene + 0x2e8, sizeof(evaluated))) return std::nullopt;

    const auto& sun = evaluated.sun_direction;
    const SceneState result{{evaluated.atmosphere, {sun[0], sun[1], sun[2], 0.f}}, evaluated.lookup_tilt};
    if (!native_scene::valid_sky_scatter(result.scatter) || !std::isfinite(result.lookup_tilt)) return std::nullopt;
    return result;
}

} // namespace native_sky_source
