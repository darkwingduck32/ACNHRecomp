#include "game_material.h"

#include <iostream>

int main() {
    using native_scene::Texture;
    using native_scene::apply_opacity;

    const Texture color{2, 1, {255, 0, 0, 255, 0, 0, 255, 0}};
    const Texture mask{4, 1, {255, 0, 0, 0, 0, 255, 0, 0, 0, 0, 255, 0, 0, 0, 0, 255}};
    const Texture expected{4, 1, {255, 0, 0, 76, 255, 0, 0, 150, 255, 0, 0, 29, 0, 0, 0, 0}};
    if (apply_opacity(color, mask) != expected) {
        std::cerr << "Bilinear cutout samples lost the original RGB or mask values\n";
        return 1;
    }

    const Texture tall{1, 4, {0, 0, 0, 255, 80, 80, 80, 255, 160, 160, 160, 255, 240, 240, 240, 255}};
    const Texture short_mask{1, 2, {112, 112, 112, 255, 184, 184, 184, 255}};
    const Texture short_result{1, 2, {57, 57, 57, 112, 183, 183, 183, 184}};
    if (apply_opacity(tall, short_mask) != short_result) {
        std::cerr << "Bilinear downsampling did not preserve the authored opacity grid\n";
        return 1;
    }
    return 0;
}
