#pragma once

#include <string_view>

namespace native_scene::layout_atlas {

struct Cell { unsigned x, y, width, height; };
struct Artwork {
    std::string_view archive, name;
    Cell cell;
    bool mirrored{}, light_paper{}, intensity_alpha{};
};

}
