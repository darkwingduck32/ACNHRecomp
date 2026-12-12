#include "game_material.h"

#include <iostream>

int main() {
    using native_scene::Texture;
    using native_scene::apply_opacity;
    using native_scene::bake_resident_expression;
    using native_scene::compose_resident_socks;
    using native_scene::pack_garment_opacity;
    using native_scene::tint_resident_skin;

    const Texture color{2, 1, {255, 0, 0, 255, 0, 0, 255, 0}};
    const Texture mask{4, 1, {255, 0, 0, 0, 0, 255, 0, 0, 0, 0, 255, 0, 0, 0, 0, 255}};
    const Texture expected{4, 1, {255, 0, 0, 76, 255, 0, 0, 150, 255, 0, 0, 29, 0, 0, 0, 0}};
    if (apply_opacity(color, mask) != expected) {
        std::cerr << "Bilinear cutout samples lost the original RGB or mask values\n";
        return 1;
    }
    const Texture garment{4, 1, {255, 0, 0, 76, 191, 0, 64, 150, 64, 0, 191, 29, 0, 0, 255, 0}};
    if (pack_garment_opacity(color, mask) != garment) {
        std::cerr << "Garment color was filtered using its unused alpha channel\n";
        return 1;
    }

    const Texture tall{1, 4, {0, 0, 0, 255, 80, 80, 80, 255, 160, 160, 160, 255, 240, 240, 240, 255}};
    const Texture short_mask{1, 2, {112, 112, 112, 255, 184, 184, 184, 255}};
    const Texture short_result{1, 2, {57, 57, 57, 112, 183, 183, 183, 184}};
    if (apply_opacity(tall, short_mask) != short_result) {
        std::cerr << "Bilinear downsampling did not preserve the authored opacity grid\n";
        return 1;
    }

    const Texture albedo{2, 1, {255, 0, 0, 255, 0, 0, 255, 0}};
    const Texture mix{2, 1, {0, 255, 255, 255, 255, 0, 0, 255}};
    const std::array<float, 3> skin{0, 1, 0};
    const std::array<float, 3> iris{0, 1, 0};
    const Texture eye{2, 1, {255, 255, 0, 255, 0, 255, 255, 255}};
    const Texture mouth{2, 1, {255, 0, 0, 255, 0, 255, 0, 255}};
    const Texture tinted{2, 1, {0, 0, 0, 255, 0, 0, 0, 0}};
    if (bake_resident_expression(albedo, mix, skin, iris) != eye ||
        bake_resident_expression(albedo, mix, skin, std::nullopt) != mouth ||
        tint_resident_skin(albedo, skin) != tinted) {
        std::cerr << "Resident eye, mouth, or skin lost its authored color inputs\n";
        return 1;
    }
    const Texture pixels{2, 1, {0, 255, 0, 255, 255, 0, 0, 0}};
    const Texture socks{2, 1, {0, 255, 0, 255, 0, 0, 255, 255}};
    if (compose_resident_socks(albedo, pixels) != socks) {
        std::cerr << "Sock composition lost the skin beneath transparent texels\n";
        return 1;
    }
    return 0;
}
