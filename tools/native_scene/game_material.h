#pragma once

#include "snapshot.h"

namespace native_scene {

// The opacity map defines the output grid used for the authored alpha test.
Texture apply_opacity(Texture color, const Texture& opacity);

}  // namespace native_scene
