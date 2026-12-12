#pragma once

#include <array>

namespace native_scene::reaction_list_atlas {

struct Cell { unsigned x, y, width, height; };
inline constexpr unsigned width = 1172, height = 712;
inline constexpr Cell panel{2, 2, 1152, 500}, arrow{2, 508, 114, 180}, empty{122, 508, 64, 64},
                      favorite{192, 508, 64, 64}, unread{262, 508, 16, 16}, cloud_dot{300, 508, 128, 128},
                      left_arrow{438, 508, 114, 180};

constexpr std::array<float, 4> uv(Cell cell) {
    return {float(cell.x) / width, float(cell.y) / height,
            float(cell.x + cell.width) / width, float(cell.y + cell.height) / height};
}

}  // namespace native_scene::reaction_list_atlas
