#include "game_asset.h"
#include "game_material.h"

#include <algorithm>
#include <iostream>
#include <stdexcept>

namespace {

void check_surface_emission(const std::filesystem::path& romfs) {
    struct Fixture {
        std::string_view model, image;
        uint32_t bones, shape, width, height;
        float intensity;
        bool fog_ignore;
        std::array<uint32_t, 2> sample_position;
        std::array<uint8_t, 4> sample;
    };
    constexpr Fixture fixtures[]{
        {"EvtobjCountdownStall", "mEvtCountdownFusen01_Emi", 1, 2, 256, 256, 1, false, {73, 122}, {239, 146, 33, 255}},
        {"EvtobjCountdownStall", "mEvtCountdownDenshoku_Emi", 1, 3, 64, 32, 13.9f, true, {8, 0}, {231, 16, 198, 255}},
        {"EvtobjLamp", "mReBody_Emi", 1, 0, 384, 384, 3, false, {292, 0}, {140, 109, 66, 255}},
        {"EvtobjChristmasGarland", "mBody_Emi", 4, 0, 128, 128, 20, true, {33, 65}, {0, 146, 181, 255}},
        {"EvtobjChristmasDecorations", "mBody_Emi", 1, 1, 128, 128, 20, true, {0, 65}, {206, 24, 132, 255}},
    };
    for (const auto& fixture : fixtures) {
        const native_scene::GameAssetArchive archive(romfs, fixture.model);
        const auto decoded = archive.field_model(fixture.model, fixture.bones, {}, {}, 1u << fixture.shape);
        const auto section = std::string(fixture.model) + " shape " + std::to_string(fixture.shape);
        if (!decoded || decoded->scene.meshes.size() != 1 || decoded->scene.textures.size() != 2)
            throw std::runtime_error("Expected base and RGB emission textures for " + section);
        const auto& mesh = decoded->scene.meshes.front();
        const auto& surface = mesh.surface_emission;
        if (!surface || surface->shape != fixture.shape || !mesh.texture || surface->texture == *mesh.texture ||
            surface->texture >= decoded->scene.textures.size() || mesh.alpha_blend || mesh.alpha_cutoff || mesh.emissive)
            throw std::runtime_error("RGB emission changed the opaque material pass for " + section);
        if (surface->uv_transform != std::array{1.0f, 1.0f, 0.0f, 0.0f} ||
            surface->intensity != fixture.intensity || surface->fog_ignore != fixture.fog_ignore)
            throw std::runtime_error("RGB emission lost authored material values for " + section);
        const auto& pixels = decoded->scene.textures[surface->texture];
        if (pixels.width != fixture.width || pixels.height != fixture.height || !pixels.srgb ||
            pixels.rgba.size() != native_scene::texture_payload_bytes(pixels))
            throw std::runtime_error("RGB emission lost the original sRGB resource for " + section);
        const auto [x, y] = fixture.sample_position;
        if (!std::ranges::equal(fixture.sample, std::span(pixels.rgba).subspan(4 * (size_t{y} * pixels.width + x), 4)))
            throw std::runtime_error("RGB emission changed the authored texel in " + std::string(fixture.image) +
                                     " for " + section);
        for (size_t i = 0; i < pixels.rgba.size(); i += 4) {
            if (pixels.rgba[i + 3] != 255)
                throw std::runtime_error("RGB emission lost its constant-one alpha swizzle for " + section);
        }
    }

    const native_scene::GameAssetArchive stall_archive(romfs, "EvtobjCountdownStall");
    const auto stall = stall_archive.field_model("EvtobjCountdownStall", 1, {}, {});
    if (!stall || stall->scene.meshes.size() != 4 ||
        std::ranges::count_if(stall->scene.meshes, [](const auto& mesh) { return mesh.surface_emission.has_value(); }) != 2)
        throw std::runtime_error("RGB emission should affect only the balloon and garland meshes on the countdown stall");

    const native_scene::GameAssetArchive plane_archive(romfs, "StrcPlaneA00");
    const auto plane = plane_archive.field_model("StrcPlaneA00", 3, {}, {});
    if (!plane || plane->scene.meshes.size() != 2 ||
        !std::ranges::all_of(plane->scene.meshes, [](const auto& mesh) {
            return mesh.joint_count == 2 && mesh.surface_emission && !mesh.alpha_blend && !mesh.alpha_cutoff;
        }))
        throw std::runtime_error("RGB emission lost the skinned plane materials or their opaque silhouettes");
}

}  // namespace

int main(int argc, char** argv) {
    if (argc > 2) {
        std::cerr << "Usage: native_scene_game_material_test [romfs]\n";
        return 1;
    }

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
    if (argc == 2) {
        try {
            check_surface_emission(argv[1]);
        } catch (const std::exception& error) {
            std::cerr << error.what() << '\n';
            return 1;
        }
    }
    return 0;
}
