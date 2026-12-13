#pragma once

#include "outdoor_lighting.h"

namespace native_scene {

// Room materials consume the evaluated lights independently of the outdoor shadow pass.
struct IndoorLighting {
    OutdoorLighting lights;
};

inline bool valid_indoor_lighting(const IndoorLighting& lighting) {
    return valid_environment_lighting(lighting.lights);
}

template<class Reader>
std::optional<IndoorLighting> read_indoor_lighting(uint64_t base, const Reader& read) {
    if (const auto lights = read_environment_lighting(base, read))
        return IndoorLighting{*lights};
    return std::nullopt;
}

}  // namespace native_scene
