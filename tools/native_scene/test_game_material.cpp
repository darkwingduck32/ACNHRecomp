#include "field_model_names.h"
#include "game_asset.h"
#include "game_material.h"
#include "game_minimap.h"
#include "game_world.h"
#include "harvested_produce.h"
#include "hud_capture/diy_recipe_atlas.h"
#include "hud_capture/camera_guide_atlas.h"
#include "hud_capture/camera_filter_atlas.h"
#include "hud_capture/tool_ring_atlas.h"
#include "hud_capture/wardrobe_atlas.h"
#ifdef _WIN32
#include "hud_capture/camera_guide_runtime_atlas.h"
#endif
#include "hud_capture/critterpedia_atlas.h"
#include "hud_capture/menu_icon_key.h"
#include "hud_capture/map_facility_atlas.h"
#include "hud_capture/nook_miles_atlas.h"
#include "hud_capture/passport_atlas.h"
#include "hud_capture/software_keyboard_atlas.h"
#include "hud_capture/phone_runtime_atlas.h"
#include "house_capture/chimney_smoke.h"
#include "hud_capture/reaction_list_atlas_layout.h"
#include "reaction_particle_profiles.h"
#include "room_environment.h"
#include "rooted_crops.h"
#include "river_ripples.h"
#include "swimming_wake.h"
#include "fire_smoke.h"
#include "shore_contact_receivers.h"
#include "shoreline_foam_clip.h"
#include "television_program.h"
#include "tree_leaf_particles.h"
#include "tree_fruits.h"
#include "../../runtime/src/nvn/nvn_bc_decode.h"

#include <algorithm>
#include <bit>
#include <iostream>
#include <ranges>
#include <stdexcept>

namespace {

void check_wardrobe_pattern(const std::filesystem::path& romfs) {
    const auto atlas = native_scene::read_wardrobe_atlas(romfs);
    const auto pattern = native_scene::wardrobe_atlas::pattern;
    uint8_t minimum = 255, maximum = 0;
    for (unsigned y = pattern.y; y < pattern.y + pattern.height; ++y) {
        for (unsigned x = pattern.x; x < pattern.x + pattern.width; ++x) {
            const auto pixel = (size_t(y) * atlas.width + x) * 4;
            if (atlas.rgba[pixel] != 255 || atlas.rgba[pixel + 1] != 255 || atlas.rgba[pixel + 2] != 255)
                throw std::runtime_error("Wardrobe pattern intensity leaked into its runtime tint");
            minimum = std::min(minimum, atlas.rgba[pixel + 3]);
            maximum = std::max(maximum, atlas.rgba[pixel + 3]);
        }
    }
    if (minimum >= maximum)
        throw std::runtime_error("Wardrobe pattern lost the original intensity mask");
}

void check_tree_fruit(const std::filesystem::path& romfs) {
    for (const auto& fruit : native_scene::tree_fruits) {
        const auto model = native_scene::GameAssetArchive(romfs, fruit.model).field_model(fruit.model, 1, {}, {}, 0, true);
        if (!model || model->scene.meshes.size() != 1) throw std::runtime_error("missing original fruit mesh: " + std::string(fruit.model));
        const auto& mesh = model->scene.meshes.front();
        if (!mesh.texture || mesh.alpha_blend || mesh.alpha_cutoff || !mesh.skin.empty())
            throw std::runtime_error("unexpected fruit material or skeleton: " + std::string(fruit.model));
    }
}

void check_harvested_produce(const std::filesystem::path& romfs) {
    for (const auto& produce : native_scene::harvested_produce) {
        const auto model = native_scene::GameAssetArchive(romfs, produce.model)
            .field_model(produce.model, 1, {}, {}, 0, true);
        if (!model || model->scene.meshes.empty() || !std::ranges::all_of(model->scene.meshes, [](const auto& mesh) {
                return mesh.texture && mesh.skin.empty() && !mesh.indices.empty();
            }))
            throw std::runtime_error("missing original harvested produce mesh: " + std::string(produce.model));
    }
}

void check_rooted_crops(const std::filesystem::path& romfs) {
    for (const auto family : native_scene::rooted_crop_families) {
        const native_scene::GameAssetArchive archive(romfs, family);
        for (const auto stage : native_scene::rooted_crop_stages) {
            const auto model = std::string(family) + std::string(stage);
            const auto scene = archive.rooted_crop(model);
            const bool mature = stage.starts_with("3Lv");
            const bool fruit = mature && (family == "PltVgtPumpkin" || family == "PltVgtPotato" ||
                                           family == "PltVgtTomato" || family == "PltVgtCarrot");
            const bool buried_fruit = stage == "2" && (family == "PltVgtTomato" || family == "PltVgtCarrot");
            const auto cutout = std::ranges::count_if(scene.meshes, [](const auto& mesh) {
                return mesh.texture && mesh.alpha_cutoff == .5f && mesh.skin.empty();
            });
            const auto graded = std::ranges::count_if(scene.meshes, [&](const auto& mesh) {
                return mesh.foliage && native_scene::valid_foliage_textures(*mesh.foliage, scene.textures) &&
                       !scene.textures[mesh.foliage->gradient].repeat_v && !mesh.alpha_cutoff &&
                       native_scene::valid_vertex_coverage(mesh);
            });
            if (scene.meshes.size() != 1u + (fruit || buried_fruit) || cutout != 1 ||
                graded != (mature && family == "PltVgtPumpkin"))
                throw std::runtime_error("missing rooted crop model or material: " + model);
        }
    }
    const auto soil = native_scene::GameAssetArchive(romfs, native_scene::rooted_crop_soil)
        .rooted_crop(native_scene::rooted_crop_soil);
    const auto& mesh = soil.meshes.front();
    if (soil.meshes.size() != 1 || !mesh.foliage || !mesh.foliage->opacity || mesh.alpha_cutoff != .5f ||
        !native_scene::valid_vertex_coverage(mesh) ||
        mesh.casts_directional_shadow || !soil.textures[mesh.foliage->gradient].repeat_v)
        throw std::runtime_error("missing authored crop soil cutout or seasonal ramp");
}

void check_interactive_trees(const std::filesystem::path& romfs) {
    constexpr std::array expected_meshes{3u, 3u, 3u, 2u, 3u};
    for (size_t i = 0; i < native_scene::interactive_trees.size(); ++i) {
        const auto& tree = native_scene::interactive_trees[i];
        const auto archive = native_scene::GameAssetArchive(romfs, tree.archive);
        const auto model = archive.field_model(tree.model, tree.bones, {}, {});
        if (!model || model->scene.meshes.size() != expected_meshes[i] || model->bindings.empty() || model->attachment != -1)
            throw std::runtime_error("missing interactive tree skeleton or material sections: " + std::string(tree.model));
        if (!std::ranges::all_of(model->scene.meshes, [&](const auto& mesh) {
                const bool material = tree.graded ? mesh.foliage && mesh.foliage->gradient < model->scene.textures.size() &&
                        model->scene.textures[mesh.foliage->gradient].repeat_v : mesh.texture.has_value();
                return material && mesh.skin.size() == mesh.positions.size() && mesh.joint_count == model->bindings.size();
            })) throw std::runtime_error("interactive tree lost its stock skin or foliage gradient: " + std::string(tree.model));
    }
}

void check_diy_recipe_art(const std::filesystem::path& romfs) {
    namespace diy = native_scene::diy_recipe_atlas;
    const auto atlas = native_scene::read_diy_recipe_atlas(romfs);
    if (atlas.width != diy::width || atlas.height != diy::height || atlas.srgb || !atlas.clamp)
        throw std::runtime_error("DIY Recipes atlas has the wrong dimensions or sampling mode");
    const auto alpha = [&](diy::Cell cell) {
        auto range = std::array<uint8_t, 2>{255, 0};
        for (unsigned y = cell.y; y < cell.y + cell.height; ++y) {
            for (unsigned x = cell.x; x < cell.x + cell.width; ++x) {
                const auto value = atlas.rgba[(size_t(y) * atlas.width + x) * 4 + 3];
                range[0] = std::min(range[0], value);
                range[1] = std::max(range[1], value);
            }
        }
        return range;
    };
    for (unsigned i = 0; i < diy::category_textures.size(); ++i) {
        const auto range = alpha(diy::category(i));
        if (range[0] == range[1]) throw std::runtime_error("DIY Recipes lost an authored category icon");
    }
    for (auto cell : {diy::cursor, diy::side_cursor, diy::can_make, diy::can_cook, diy::new_left,
                      diy::new_right, diy::favorite}) {
        const auto range = alpha(cell);
        if (range[0] == range[1]) throw std::runtime_error("DIY Recipes lost authored control artwork");
    }
    if (alpha(diy::background) != std::array<uint8_t, 2>{255, 255})
        throw std::runtime_error("DIY Recipes background must cover the scene");
    for (const char* archive : {"Layout_DIYRecipeIcon_ToolAxe", "Layout_CookingIcon_FtrBeaglesandCarrot",
                                "Layout_MenuIcon_DIYWoodNormal", "Layout_MenuIcon_OreClay",
                                "Layout_MenuIcon_OreIron", "Layout_MenuIcon_Kabu"}) {
        const auto preview = native_scene::read_diy_recipe_thumbnail(romfs, archive);
        bool clear = false, opaque = false;
        for (size_t i = 3; i < preview.rgba.size(); i += 4) {
            clear |= preview.rgba[i] == 0;
            opaque |= preview.rgba[i] >= 244;
        }
        const auto extent = std::string_view(archive).starts_with("Layout_MenuIcon_") ? 128u : 256u;
        if (preview.width != extent || preview.height != extent || !clear || !opaque)
            throw std::runtime_error("DIY preview lost the authored cutout");
    }
}

void check_nook_phone_art(const std::filesystem::path& romfs) {
    namespace phone = native_scene::phone_atlas;
    static_assert(phone::runtime_texture != native_scene::diy_recipe_atlas::texture);
    const auto atlas = native_scene::load_nook_phone_atlas(romfs);
    if (atlas.width != phone::width || atlas.height != phone::height || atlas.srgb || !atlas.clamp)
        throw std::runtime_error("NookPhone atlas has the wrong dimensions or sampling mode");
    for (const auto cell : {phone::icon(7), phone::icon(12), phone::icon(13),
                            phone::wipe_icon(10), phone::wipe_icon(11), phone::wipe_effect(0)}) {
        bool clear = false, opaque = false;
        for (unsigned y = cell.y; y < cell.y + cell.height; ++y) {
            for (unsigned x = cell.x; x < cell.x + cell.width; ++x) {
                const auto alpha = atlas.rgba[(size_t(y) * atlas.width + x) * 4 + 3];
                clear |= alpha == 0;
                opaque |= alpha >= 244;
            }
        }
        if (!clear || !opaque) throw std::runtime_error("NookPhone app artwork lost its authored cutout");
    }
}

void check_nook_miles_art(const std::filesystem::path& romfs) {
    namespace miles = native_scene::nook_miles_atlas;
    const auto atlas = native_scene::read_nook_miles_atlas(romfs);
    if (atlas.width != miles::width || atlas.height != miles::height || atlas.srgb || !atlas.clamp)
        throw std::runtime_error("Nook Miles atlas has the wrong dimensions or sampling mode");
    for (const auto cell : {miles::card_corner, miles::quest_cap, miles::stamp(1), miles::miles_icon}) {
        bool visible = false;
        for (unsigned y = cell.y; y < cell.y + cell.height; ++y)
            for (unsigned x = cell.x; x < cell.x + cell.width; ++x)
                visible |= atlas.rgba[(size_t(y) * atlas.width + x) * 4 + 3] >= 240;
        if (!visible) throw std::runtime_error("Nook Miles lost authored card, balance or quest artwork");
    }
    constexpr std::string_view daily = "Layout_DailyQuestIcon_DailyQuest26";
    static_assert(native_scene::menu_icon::archive_key(daily) ==
                  native_scene::menu_icon::key("DailyQuest26", native_scene::menu_icon::Family::daily_quest));
    const auto icon = native_scene::read_diy_recipe_thumbnail(romfs, daily);
    if (icon.width != 256 || icon.height != 256 || !icon.clamp || icon.rgba[3] != 0)
        throw std::runtime_error("Nook Miles daily quest lost its authored icon");
}

void check_passport_art(const std::filesystem::path& romfs) {
    namespace passport = native_scene::passport_atlas;
    static_assert(passport::texture != native_scene::nook_miles_atlas::texture);
    const auto atlas = native_scene::read_passport_atlas(romfs);
    if (atlas.width != passport::width || atlas.height != passport::height || atlas.srgb || !atlas.clamp)
        throw std::runtime_error("Passport atlas has the wrong dimensions or sampling mode");
    const auto check_art = [&](passport::Cell cell) {
        uint8_t low = 255, high = 0;
        for (unsigned y = cell.y; y < cell.y + cell.height; ++y)
            for (unsigned x = cell.x; x < cell.x + cell.width; ++x) {
                const auto alpha = atlas.rgba[(size_t(y) * atlas.width + x) * 4 + 3];
                low = std::min(low, alpha);
                high = std::max(high, alpha);
            }
        if (high <= low) throw std::runtime_error("Passport lost authored artwork");
    };
    for (const auto cell : {passport::card_tl, passport::card_bl, passport::palm, passport::portrait_tl,
                            passport::island, passport::popup_tl, passport::popup_bl, passport::editor_dots,
                            passport::editor_up, passport::editor_down, passport::editor_scroll})
        check_art(cell);
    for (unsigned i = 0; i < passport::fruits.size(); ++i) check_art(passport::fruit(i));
    for (unsigned i = 0; i < passport::zodiac.size(); ++i) check_art(passport::birthday(i));
}

void check_software_keyboard_art(const std::filesystem::path& romfs) {
    namespace keyboard = native_scene::software_keyboard_atlas;
    const auto atlas = native_scene::read_software_keyboard_atlas(romfs);
    if (atlas.width != keyboard::width || atlas.height != keyboard::height || atlas.srgb || !atlas.clamp)
        throw std::runtime_error("Software keyboard artwork has the wrong dimensions or sampling mode");
    for (const auto cell : {keyboard::board_tl, keyboard::board_bl, keyboard::key_tl, keyboard::key_br,
                            keyboard::profile, keyboard::shift, keyboard::erase, keyboard::switch_keys}) {
        bool clear = false, visible = false;
        for (unsigned y = cell.y; y < cell.y + cell.height; ++y) {
            for (unsigned x = cell.x; x < cell.x + cell.width; ++x) {
                const auto alpha = atlas.rgba[(size_t(y) * atlas.width + x) * 4 + 3];
                clear |= alpha < 20;
                visible |= alpha > 220;
            }
        }
        if (!clear || !visible) throw std::runtime_error("Software keyboard lost authored artwork coverage");
    }
}

void check_critterpedia_art(const std::filesystem::path& romfs) {
    namespace book = native_scene::critterpedia_atlas;
    const auto atlas = native_scene::read_critterpedia_atlas(romfs);
    if (atlas.width != book::width || atlas.height != book::height || atlas.srgb || !atlas.clamp)
        throw std::runtime_error("Critterpedia atlas has the wrong dimensions or sampling mode");
    for (const auto cell : book::category) {
        bool clear = false, opaque = false;
        for (unsigned y = cell.y; y < cell.y + cell.height; ++y) {
            for (unsigned x = cell.x; x < cell.x + cell.width; ++x) {
                const auto alpha = atlas.rgba[(size_t(y) * atlas.width + x) * 4 + 3];
                clear |= alpha == 0;
                opaque |= alpha >= 244;
            }
        }
        if (!clear || !opaque) throw std::runtime_error("Critterpedia lost its original category cutout");
    }
    for (const std::string_view archive : {"Layout_BookInsectIcon_InsectAburazemi", "Layout_BookFishIcon_FishAji",
                                           "Layout_BookDiveFishIcon_DiveFishAkoyagai"}) {
        if (!native_scene::menu_icon::archive_key(archive)) throw std::runtime_error("missing Critterpedia menu key");
        const auto image = native_scene::read_diy_recipe_thumbnail(romfs, archive);
        bool clear = false, opaque = false;
        for (size_t i = 3; i < image.rgba.size(); i += 4) {
            clear |= image.rgba[i] == 0;
            opaque |= image.rgba[i] >= 244;
        }
        if (!clear || !opaque || !image.clamp) throw std::runtime_error("Critterpedia lost an original creature cutout");
    }
}

void check_pocket_icon_art(const std::filesystem::path& romfs) {
    namespace icon = native_scene::menu_icon;
    static_assert(icon::archive_key("Layout_MenuIcon_Net") == icon::key("Net", icon::Family::pocket));
    static_assert(icon::archive_key("Layout_GardeningIcon_Net") != icon::archive_key("Layout_MenuIcon_Net"));
    for (const char* archive : {"Layout_MenuIcon_Net", "Layout_MenuIcon_Apple", "Layout_MenuIcon_WBagBlack",
                                "Layout_GardeningIcon_GardenEditPltAzaleaPink",
                                "Layout_FtrIcon_TopsTexTopTshirtsHHellofr0", "Layout_FtrIcon_BottomsTexPantsNormalDenim1"}) {
        const auto image = native_scene::read_diy_recipe_thumbnail(romfs, archive);
        if (image.width != 128 || image.height != 128 || image.srgb || !image.clamp ||
            image.rgba.size() != 128u * 128u * 4u)
            throw std::runtime_error("Pockets icon lost its original layout: " + std::string(archive));
        bool clear = false, opaque = false;
        for (size_t i = 3; i < image.rgba.size(); i += 4) {
            clear |= image.rgba[i] == 0;
            opaque |= image.rgba[i] >= 244;
        }
        if (!clear || !opaque) throw std::runtime_error("Pockets icon lost its original cutout");
    }
}

void check_full_map_art(const std::filesystem::path& romfs) {
    using namespace native_scene;
    using minimap::FullMapArt;
    GameMinimap map(romfs);
    const auto& [atlas, windows, opaque_background] = map.markers();
    if (!opaque_background || windows.size() != static_cast<size_t>(FullMapArt::end) ||
        atlas.rgba.size() != size_t(atlas.width) * atlas.height * 4)
        throw std::runtime_error("Full island map did not provide an authored artwork atlas");
    const auto alpha_range = [&](size_t slot) {
        const auto& bounds = windows.at(slot);
        const uint32_t left = std::lround(bounds[0] * atlas.width), top = std::lround(bounds[1] * atlas.height);
        const uint32_t right = std::lround(bounds[2] * atlas.width), bottom = std::lround(bounds[3] * atlas.height);
        auto range = std::array<uint8_t, 2>{255, 0};
        for (uint32_t y = top; y < bottom; ++y) {
            for (uint32_t x = left; x < right; ++x) {
                const auto value = atlas.rgba[(size_t(y) * atlas.width + x) * 4 + 3];
                range[0] = std::min(range[0], value);
                range[1] = std::max(range[1], value);
            }
        }
        return range;
    };
    const auto sea = alpha_range(static_cast<size_t>(FullMapArt::sea_pattern));
    const auto cursor = alpha_range(static_cast<size_t>(FullMapArt::cursor));
    const auto side_cursor = alpha_range(static_cast<size_t>(FullMapArt::side_cursor));
    const auto museum = alpha_range(minimap::full_marker_offset + minimap::marker_texture(minimap::Icon::museum, 1));
    if (sea[0] >= sea[1] || cursor[0] >= cursor[1] || side_cursor[0] >= side_cursor[1] || museum[0] >= museum[1] ||
        alpha_range(static_cast<size_t>(FullMapArt::background)) != std::array<uint8_t, 2>{255, 255})
        throw std::runtime_error("Full island map lost the authored marker or panel coverage");
    const auto& base = windows.at(static_cast<size_t>(FullMapArt::background));
    const uint32_t x = std::lround(base[0] * atlas.width), y = std::lround(base[1] * atlas.height);
    for (uint32_t dy = y - 1; dy <= y + 1; ++dy) {
        for (uint32_t dx = x - 1; dx <= x + 1; ++dx) {
            const size_t pixel = (size_t(dy) * atlas.width + dx) * 4;
            if (atlas.rgba[pixel] < 100 || atlas.rgba[pixel + 3] != 255)
                throw std::runtime_error("Full island map backdrop must fill the bilinear filter footprint");
        }
    }

    namespace facility = map_facility_atlas;
    const auto buildings = read_map_facility_atlas(romfs);
    if (buildings.width != facility::width || buildings.height != facility::height)
        throw std::runtime_error("Full island map did not provide its facility artwork");
    const auto alpha = [&](uint32_t px, uint32_t py) {
        return buildings.rgba[(size_t(py) * buildings.width + px) * 4 + 3];
    };
    for (size_t i = 0; i < facility::pictures.size(); ++i) {
        const auto [left, top, width, height] = facility::cell(i);
        bool clear = false, opaque = false;
        for (uint32_t dy = 0; dy < height; ++dy) {
            for (uint32_t dx = 0; dx < width; ++dx) {
                const auto value = alpha(left + dx, top + dy);
                clear |= value == 0;
                opaque |= value >= 240;
                if (i >= facility::illustrations && value != alpha(left + width - 1 - dx, top + dy))
                    throw std::runtime_error("Full island map lost its mirrored facility plate");
            }
        }
        if (!clear || !opaque) throw std::runtime_error("Full island map lost a facility cutout");
    }
}

void check_camera_guide_art(const std::filesystem::path& romfs) {
    namespace camera = native_scene::camera_guide_atlas;
    namespace filter = native_scene::camera_filter_atlas;
    const auto grades = native_scene::read_camera_filter_atlas(romfs);
    if (grades.width != filter::width || grades.height != filter::height)
        throw std::runtime_error("Camera filter atlas has an unexpected extent");
    constexpr auto extent = filter::lut_extent;
    constexpr unsigned monochrome = uint32_t(filter::Preset::monochrome) - 1;
    for (unsigned preset = 0; preset < filter::recipes.size(); ++preset) {
        const auto row = [&](unsigned y) {
            const auto at = size_t(filter::lut_first_row + preset * extent + y) * grades.width * 4;
            return std::span(grades.rgba).subspan(at, extent * extent * 4);
        };
        if (std::ranges::equal(row(0).first(4), row(extent - 1).last(4)))
            throw std::runtime_error("Camera color correction became constant");
        for (unsigned y = 0; y < extent; ++y) {
            const auto pixels = row(y);
            for (unsigned x = 0; x < pixels.size(); x += 4) {
                if (pixels[x + 3] != 255 || (preset == monochrome &&
                    (pixels[x] != pixels[x + 1] || pixels[x + 1] != pixels[x + 2])))
                    throw std::runtime_error("invalid Camera color correction sample");
            }
        }
    }
#ifdef _WIN32
    const auto atlas = native_scene::load_camera_guide_atlas(romfs);
    for (unsigned index = 0; index < camera::buttons.size(); ++index) {
        const auto cell = camera::button(index);
        bool covered = false;
        for (unsigned y = cell.y; y < cell.y + cell.height && !covered; ++y)
            for (unsigned x = cell.x; x < cell.x + cell.width && !covered; ++x)
                covered = atlas.rgba[(size_t(y) * atlas.width + x) * 4 + 3] != 0;
        if (!covered) throw std::runtime_error("Camera guide lost a ParkExt controller glyph");
    }
#else
    const auto atlas = native_scene::read_camera_guide_atlas(romfs);
#endif
    if (atlas.width != camera::width || atlas.height != camera::height)
        throw std::runtime_error("Camera guide artwork atlas extent differs from its source layout");
    for (const auto cell : {camera::zoom_in, camera::gauge, camera::filter, camera::finder_center, camera::corners[0]}) {
        auto min_alpha = 255u, max_alpha = 0u;
        for (unsigned y = cell.y; y < cell.y + cell.height; ++y) {
            for (unsigned x = cell.x; x < cell.x + cell.width; ++x) {
                const auto alpha = unsigned(atlas.rgba[(size_t(y) * atlas.width + x) * 4 + 3]);
                min_alpha = std::min(min_alpha, alpha);
                max_alpha = std::max(max_alpha, alpha);
            }
        }
        if (min_alpha >= max_alpha) throw std::runtime_error("Camera guide artwork lost authored coverage");
    }
}

uint64_t opacity_hash(std::span<const uint8_t> pixels) {
    uint64_t hash = 14695981039346656037ull;
    for (size_t pixel = 3; pixel < pixels.size(); pixel += 4)
        hash = (hash ^ pixels[pixel]) * 1099511628211ull;
    return hash;
}

void check_chimney_smoke(const std::filesystem::path& romfs) {
    using namespace native_scene::chimney_smoke;
    native_scene::GameReactionArchive effects(romfs);
    const auto smoke = effects.decode(name, 0, 0);
    if (smoke.meshes.size() != 1 || smoke.textures.size() != 1) throw std::runtime_error("Missing chimney smoke surface");
    const auto& mesh = smoke.meshes.front();
    const auto& atlas = smoke.textures.front();
    if (!mesh.alpha_blend || mesh.alpha_cutoff || !mesh.rigid_wave || !mesh.soft_depth ||
        !mesh.soft_depth->chimney_smoke || mesh.soft_depth->fade_range != depth_fade ||
        atlas.width != 2 * texture_stride || atlas.height != texture_stride || atlas.srgb)
        throw std::runtime_error("Chimney smoke lost its authored textures or depth fade");
    const auto a = [&](unsigned x, unsigned y) { return atlas.rgba[(size_t(y) * atlas.width + x) * 4 + 3]; };
    if (a(texture_stride + texture_side / 2, texture_side / 2) <= a(texture_stride + 1, 1))
        throw std::runtime_error("Chimney smoke lost its authored silhouette");
}

void check_rain_streak(const std::filesystem::path& romfs) {
    const auto rain = native_scene::GameReactionArchive(romfs).decode("Env_Rain", 0, 0);
    const auto& mesh = rain.meshes.at(0);
    const auto& mask = rain.textures.at(mesh.texture.value());
    if (!mesh.alpha_blend || !mesh.rigid_wave || mesh.casts_directional_shadow || !mesh.soft_depth ||
        !mesh.soft_depth->rain_streak || !mesh.soft_depth->unlit_pigment || mesh.indices.size() != 6 ||
        mask.width != 128 || mask.height != 128 || !mask.clamp || mask.srgb || mask.lower_mips.size() != 7 ||
        !native_scene::valid_texture_mips(mask))
        throw std::runtime_error("Outdoor rain lost its authored streak material or mip chain");
    uint8_t low = 255, high = 0;
    for (size_t i = 0; i < mask.rgba.size(); i += 4) {
        if (mask.rgba[i] != 255 || mask.rgba[i + 1] != 255 || mask.rgba[i + 2] != 255)
            throw std::runtime_error("Outdoor rain mask overwrote the evaluated streak color");
        low = std::min(low, mask.rgba[i + 3]);
        high = std::max(high, mask.rgba[i + 3]);
    }
    if (low >= high) throw std::runtime_error("Outdoor rain lost its authored alpha swizzle");
}

void check_surface_splash(const std::filesystem::path& romfs) {
    native_scene::GameReactionArchive effects(romfs);
    constexpr std::array<std::pair<std::string_view, uint32_t>, 5> layers{{
        {"Env_RainSplash", 0}, {"Joro_Damp", 1}, {"Joro_DampSp", 1},
        {"Joro_WaterSplash", 0}, {"Joro_WaterSplash", 1},
    }};
    for (const auto& [name, layer] : layers) {
        const bool ring = name == "Joro_WaterSplash" && layer == 1;
        const auto splash = effects.decode(name, layer, 0);
        const auto& mesh = splash.meshes.at(0);
        const auto& mask = splash.textures.at(mesh.texture.value());
        if (!mesh.alpha_blend || !mesh.rigid_wave || mesh.casts_directional_shadow || !mesh.soft_depth ||
            !mesh.soft_depth->surface_splash || mesh.soft_depth->unlit_pigment != ring || mesh.soft_depth->particle_surface ||
            mesh.indices.size() != 6 || mask.width != (ring ? 128u : 32u) || mask.height != (ring ? 128u : 16u) ||
            mask.clamp != ring || mask.srgb || mask.lower_mips.size() != (ring ? 7u : 5u) ||
            !native_scene::valid_texture_mips(mask))
            throw std::runtime_error("Surface splash lost its shared billboard material or original mip chain");
        uint8_t low = 255, high = 0;
        for (size_t i = 0; i < mask.rgba.size(); i += 4) {
            if (mask.rgba[i] != 255 || mask.rgba[i + 1] != 255 || mask.rgba[i + 2] != 255)
                throw std::runtime_error("Surface splash mask tinted the evaluated particle pigment");
            low = std::min(low, mask.rgba[i + 3]);
            high = std::max(high, mask.rgba[i + 3]);
        }
        if (low >= high) throw std::runtime_error("Surface splash lost its authored alpha swizzle");
    }
}

void check_lit_field_billboards(const std::filesystem::path& romfs) {
    using namespace native_scene;
    GameReactionArchive effects(romfs);
    const auto droplets = effects.decode("Tool_EatSplashWet", 0, 0);
    const auto& quad = droplets.meshes.at(0);
    const auto& mask = droplets.textures.at(quad.texture.value());
    if (droplets.meshes.size() != 1 || quad.indices.size() != 6 || !quad.alpha_blend ||
        !quad.soft_depth || !quad.soft_depth->particle_surface ||
        quad.soft_depth->particle_surface->mode != ParticleSurfaceMode::field_burst ||
        quad.soft_depth->fade_range != 0.f || mask.width != 64 || mask.height != 64 ||
        mask.clamp || mask.srgb || !valid_texture_mips(mask))
        throw std::runtime_error("Wet eating droplets lost the original mask or lit hard-depth material");
    for (size_t pixel = 0; pixel < mask.rgba.size(); pixel += 4)
        if (mask.rgba[pixel] != mask.rgba[pixel + 3])
            throw std::runtime_error("Wet eating droplets need the original intensity and opacity swizzle");

    const auto crumbs = effects.decode("Tool_EatSplash", 0, 0);
    const auto& billboard = crumbs.meshes.at(0);
    const auto& mapped = billboard.soft_depth.value().particle_surface.value();
    const auto& intensity = crumbs.textures.at(billboard.texture.value());
    const auto& normal = crumbs.textures.at(mapped.secondary_texture);
    if (crumbs.meshes.size() != 1 || billboard.indices.size() != 6 || !billboard.alpha_blend ||
        mapped.mode != ParticleSurfaceMode::mapped_field_burst || mapped.mask_texture ||
        billboard.soft_depth->fade_range != 0.f || billboard.soft_depth->alpha_reference != .5f ||
        intensity.width != 128 || intensity.height != 64 || intensity.srgb || intensity.clamp ||
        normal.width != 64 || normal.height != 32 || !normal.bc5_signed || normal.clamp ||
        intensity.lower_mips.size() != 7 || normal.lower_mips.size() != 6 ||
        !valid_texture_mips(intensity) || !valid_texture_mips(normal))
        throw std::runtime_error("Dry eating crumbs lost the original intensity, signed normal, or coverage");
}

void check_fishing_particles(const std::filesystem::path& romfs) {
    native_scene::GameReactionArchive effects(romfs);
    struct Layer { const char* name; uint32_t material, side; };
    const std::array layers{
        Layer{"Fish_FloatIn", 0, 128}, Layer{"Fish_FloatIn", 1, 128}, Layer{"Fish_FloatIn", 2, 64},
        Layer{"Fish_BackDripping", 0, 64}, Layer{"Fish_FloatInWait", 0, 128},
        Layer{"Fish_FishPreHit", 0, 128}, Layer{"Fish_FishPreHit", 1, 128},
        Layer{"Fish_FishHit", 0, 128}, Layer{"Fish_FishHit", 1, 128},
        Layer{"Fish_FloatFight", 0, 128}, Layer{"Fish_FloatFight", 1, 128}, Layer{"Fish_FloatFight", 2, 64},
        Layer{"Fish_FishSSmall", 0, 64}, Layer{"Fish_FishSmall", 0, 128}, Layer{"Fish_FishSmall", 1, 64},
        Layer{"Fish_FishNormally", 0, 128}, Layer{"Fish_FishNormally", 1, 64}, Layer{"Fish_FishLarge", 0, 64},
    };
    for (const auto& [name, material, side] : layers) {
        const auto scene = effects.decode(name, material, 0);
        if (scene.meshes.size() != 1 || scene.textures.size() != 1)
            throw std::runtime_error("Fishing lost an authored particle layer");
        const auto& mesh = scene.meshes.front();
        const auto& texture = scene.textures.front();
        if (!mesh.alpha_blend || !mesh.rigid_wave || !mesh.soft_depth || !mesh.soft_depth->unlit_pigment ||
            texture.width != side || texture.height != side)
            throw std::runtime_error("Invalid fishing particle texture or material");
        bool transparent = false, visible = false;
        for (size_t i = 3; i < texture.rgba.size(); i += 4) {
            transparent |= texture.rgba[i] <= 2;
            visible |= texture.rgba[i] > 32;
        }
        if (!visible || !transparent) throw std::runtime_error("Fishing particle lost its authored silhouette");
    }
}

void check_reaction_list_atlas(const std::filesystem::path& romfs) {
    using namespace native_scene::reaction_list_atlas;
    const auto atlas = native_scene::read_reaction_list_atlas(romfs);
    if (atlas.width != width || atlas.height != height || atlas.rgba.size() != size_t(width) * height * 4)
        throw std::runtime_error("Unexpected reaction list atlas dimensions");
    const auto alpha = [&](Cell cell, unsigned x, unsigned y) {
        return atlas.rgba[4 * (size_t(cell.y + y) * width + cell.x + x) + 3];
    };
    for (const auto cell : {panel, arrow, left_arrow, empty, favorite, unread, cloud_dot}) {
        uint8_t low = 255, high = 0;
        for (unsigned y = 0; y < cell.height; ++y) for (unsigned x = 0; x < cell.width; ++x) {
            const auto coverage = alpha(cell, x, y);
            low = std::min(low, coverage);
            high = std::max(high, coverage);
        }
        if (low != 0 || high < 224) throw std::runtime_error("Reaction list art lost authored mask coverage");
    }
    for (unsigned y = 0; y < panel.height; ++y) for (unsigned x = 0; x < panel.width / 2; ++x)
        if (alpha(panel, x, y) != alpha(panel, panel.width - 1 - x, y))
            throw std::runtime_error("Reaction list panel lost the mirrored authored artwork");
    for (unsigned y = 0; y < arrow.height; ++y) for (unsigned x = 0; x < arrow.width; ++x)
        if (alpha(left_arrow, x, y) != alpha(arrow, arrow.width - 1 - x, y))
            throw std::runtime_error("Reaction list arrows lost their opposing directions");
}

void check_pocket_artwork(const std::filesystem::path& romfs) {
    const auto art = native_scene::read_pocket_artwork(romfs);
    const std::array fixtures{
        std::tuple{&art.panels[0], 606u, 394u}, std::tuple{&art.panels[1], 576u, 432u},
        std::tuple{&art.panels[2], 576u, 500u}, std::tuple{&art.slot, 128u, 128u},
        std::tuple{&art.equipped, 64u, 64u}, std::tuple{&art.cursor, 96u, 96u},
        std::tuple{&art.action_panel, 320u, 256u}, std::tuple{&art.wallet_base, 128u, 128u},
        std::tuple{&art.wallet_icon, 96u, 96u}, std::tuple{&art.clothing_base, 64u, 128u},
        std::tuple{&art.clothing_icon, 128u, 128u}, std::tuple{&art.item_balloon, 128u, 128u},
    };
    for (const auto& [image, width, height] : fixtures) {
        if (image->width != width || image->height != height || image->rgba.size() != size_t(width) * height * 4)
            throw std::runtime_error("Unexpected pocket artwork dimensions");
        uint8_t low = 255, high = 0;
        for (size_t i = 3; i < image->rgba.size(); i += 4) {
            low = std::min(low, image->rgba[i]);
            high = std::max(high, image->rgba[i]);
        }
        if (low > 16 || high < 224) throw std::runtime_error("Pocket artwork lost authored mask coverage");
    }
}

void check_resident_preload(const std::filesystem::path& romfs) {
    const native_scene::GameAssetArchive player(romfs, "PlayerBody");
    struct Fixture {
        std::string_view archive, expression;
        size_t variants;
        uint64_t albedo, mix;
        bool eye;
    };
    constexpr Fixture fixtures[]{
        {"PlayerEye16", "mEye_5", 16, 0xbcaec22d1e4da649ull, 0xf62b3630190dc422ull, true},
        {"PlayerMouth03", "mMouth_1", 9, 0x3aea1880862642a3ull, 0xe68c31149b71aaebull, false},
    };
    native_scene::GameArchiveCache archives(romfs);
    for (const auto& fixture : fixtures) {
        constexpr uint32_t loading_frame = 42;
        if (!archives.preload(fixture.archive, loading_frame))
            throw std::runtime_error("The observed resident expression archive did not preload");
        uint32_t reused_from = 0;
        const native_scene::GameAssetArchive::ArchiveLookup lookup = [&](std::string_view name) {
            return archives.open(name, &reused_from);
        };
        const auto active = player.resident_expression(fixture.expression, 1, fixture.archive, fixture.albedo,
                                                       fixture.mix, 0, lookup);
        const auto textures = archives.open(fixture.archive);
        const auto family = textures.resident_expression_bindings(fixture.eye);
        const auto binding = std::ranges::find(family, fixture.expression, &native_scene::ResidentExpressionBinding::expression);
        if (family.size() != fixture.variants || binding == family.end() ||
            binding->albedo != fixture.albedo || binding->mix != fixture.mix)
            throw std::runtime_error("Resident preload did not fingerprint the original expression family");
        const auto prepared = player.resident_expression_from(textures, fixture.expression, 1, binding->albedo, binding->mix);
        if (reused_from != loading_frame || !active || !prepared || prepared->textures != active->scene.textures ||
            prepared->meshes.size() != 1 ||
            prepared->meshes.front().positions != active->scene.meshes.front().positions ||
            player.resident_expression_from(textures, fixture.expression, 1, fixture.albedo, fixture.mix ^ 1))
            throw std::runtime_error("Resident preload differed from exact live expression decoding");
    }
}

void check_signed_resident_faces(const std::filesystem::path& romfs) {
    const native_scene::GameAssetArchive player(romfs, "PlayerBody");
    struct Fixture {
        std::string_view archive, expression;
        size_t variants;
        uint64_t albedo, mix, normal;
        bool eye;
    };
    constexpr Fixture fixtures[]{
        {"PlayerEye16", "mEye_5", 16, 0xbcaec22d1e4da649ull, 0xf62b3630190dc422ull, 0x831b98836f03df4cull, true},
        {"PlayerMouth03", "mMouth_1", 9, 0x3aea1880862642a3ull, 0xe68c31149b71aaebull, 0x79626cad854fc4a4ull, false},
    };
    for (const auto& fixture : fixtures) {
        const native_scene::GameAssetArchive textures(romfs, fixture.archive);
        const auto family = textures.resident_expression_bindings(fixture.eye, true);
        const auto binding = std::ranges::find(family, fixture.expression, &native_scene::ResidentExpressionBinding::expression);
        if (family.size() != fixture.variants || binding == family.end() || binding->normal != fixture.normal)
            throw std::runtime_error("Signed resident preload lost an observed normal binding");
        const auto base = player.resident_expression(fixture.expression, 1, fixture.archive, fixture.albedo, fixture.mix);
        const auto signed_face = player.resident_expression_from(textures, fixture.expression, 1,
                                                                fixture.albedo, fixture.mix, fixture.normal);
        if (!base || !signed_face || signed_face->meshes.size() != 1 || signed_face->textures.size() != 4 ||
            signed_face->textures.front() != base->scene.textures.front() ||
            player.resident_expression_from(textures, fixture.expression, 1, fixture.albedo, fixture.mix, fixture.normal ^ 1))
            throw std::runtime_error("Signed resident face changed the fallback or accepted an unrelated normal");
        const auto& mesh = signed_face->meshes.front();
        const auto& face = mesh.resident_face;
        if (!face || face->eye != fixture.eye || face->skin != std::array{0.91f, 0.47f, 0.25f} ||
            face->rim != std::array{0.70f, 0.f, 0.09f} || mesh.joint_count != 30 ||
            mesh.surface_normals.size() != mesh.positions.size() || mesh.surface_tangents.size() != mesh.positions.size() ||
            !signed_face->textures.at(face->albedo).srgb || signed_face->textures.at(face->mix).srgb ||
            !signed_face->textures.at(face->normal).bc5_signed)
            throw std::runtime_error("Signed resident face lost the authored texture roles, palette or skin colors");
    }

    const native_scene::GameAssetArchive eye_bite(romfs, "PlayerEyeBite02");
    const auto family = eye_bite.resident_expression_bindings(true, true);
    const auto find = [&](std::string_view name) {
        const auto match = std::ranges::find(family, name, &native_scene::ResidentExpressionBinding::expression);
        if (match == family.end()) throw std::runtime_error("Signed resident eye fixture is missing");
        return *match;
    };
    const auto open = find("mEye_0"), alternate = find("mEye_8");
    if (open.albedo != alternate.albedo || open.mix != alternate.mix || open.normal == alternate.normal)
        throw std::runtime_error("Signed resident normal-only expression pair lost its distinct data");
}

void check_original_mesh_bounds(const std::filesystem::path& romfs) {
    using namespace native_scene;
    const GameAssetArchive cliff(romfs, "FldUnitCliff");
    const auto terrain = cliff.mesh_bounds("Cliff0A_0", "Cliff__mCliff");
    if (!terrain || terrain->lo != std::array{-5.f, -15.f, -5.f} ||
        terrain->hi != std::array{5.f, -.390625f, 5.f})
        throw std::runtime_error("Position-only terrain bounds differ from the authored cliff");

    GameArchiveCache archives(romfs);
    GameWorldAssets world(archives, true, true);
    WorldMeshRecipe recipe{
        .archive = "PltTreeOak", .model = "PltTreeOak4", .shape = "TrunkBottom__mPltTreeOakTrunk",
        .material = {.color = WorldTextureSource{"missing_bounds_test_archive", "missing_texture"}},
        .foreground = true,
    };
    const auto bounds = world.bounds(recipe);
    recipe.material = {};
    GameWorldAssets draw_batch(archives, true, true);
    const auto mesh = draw_batch.decode(recipe).meshes.front();
    const auto full = rigid_bounds::local_bounds(mesh.positions);
    if (!bounds || !full || bounds->lo != full->lo || bounds->hi != full->hi)
        throw std::runtime_error("Position-only world bounds differ from the authored oak trunk");
    if (const auto stats = archives.stats(); stats.opens != 1 || stats.hits != 1)
        throw std::runtime_error("The mesh batch decompressed the first-view archive again");
    recipe.bindings.push_back({});
    if (world.bounds(recipe)) throw std::runtime_error("Position-only bounds admitted an evaluated palette");

    const GameAssetArchive office(romfs, "StrcOfficeA01");
    if (office.mesh_bounds("StrcOfficeA01", "EntranceParts01_low__mWall"))
        throw std::runtime_error("Position-only bounds admitted an authored skin stream");
}

void check_shared_world_archive_cache(const std::filesystem::path& romfs) {
    using namespace native_scene;
    GameArchiveCache archives(romfs);
    const auto open_field = [&] { return archives.open("FldUnit"); };
    std::array requests{std::async(std::launch::async, open_field),
                        std::async(std::launch::async, open_field),
                        std::async(std::launch::async, open_field)};
    const auto field = requests.front().get();
    for (size_t i = 1; i < requests.size(); ++i)
        if (requests[i].get().storage_bytes() != field.storage_bytes())
            throw std::runtime_error("Parallel archive requests did not return the same original bytes");
    const auto reused = archives.stats();
    if (reused.opens != 1 || reused.hits != 2 || reused.retained_bytes != field.storage_bytes())
        throw std::runtime_error("Parallel manifest workers decompressed FldUnit more than once");

    const auto lead_bytes = archives.preload("RoomMdlFloor6x6", 42);
    if (!lead_bytes || archives.preload("RoomMdlFloor6x6", 43))
        throw std::runtime_error("Room archive prefetch did not retain exactly one copy");
    uint32_t ready_before_demand = 0;
    const auto room = archives.open("RoomMdlFloor6x6", &ready_before_demand);
    if (room.storage_bytes() != lead_bytes || ready_before_demand != 42)
        throw std::runtime_error("Room archive demand missed the archive prepared during loading");
    archives.open("RoomMdlFloor6x6", &ready_before_demand);
    if (ready_before_demand || archives.stats().opens != 2)
        throw std::runtime_error("The viewer decompressed or credited the same prior room preload twice");

    GameArchiveCache limited(romfs, field.storage_bytes());
    const auto retained = limited.open("FldUnit");
    const auto oak = limited.open("PltTreeOak");
    if (limited.stats().retained_bytes != oak.storage_bytes())
        throw std::runtime_error("The archive cache exceeded its retained byte capacity");
    if (limited.open("FldUnit").storage_bytes() != retained.storage_bytes() ||
        limited.stats().opens != 3 || limited.stats().retained_bytes != field.storage_bytes())
        throw std::runtime_error("An evicted archive could not be reopened while a prior caller retained it");
}

void check_probe_terrain(const std::filesystem::path& romfs) {
    using namespace native_scene;
    const GameAssetArchive source(romfs, "FldEnvMap"), field(romfs, "FldUnit");
    const auto proxy = source.probe_terrain(field);
    const auto verify_mesh = [&](const Mesh& mesh, std::string_view shape, size_t elements) {
        const auto authored = source.mesh("FldEnvMap", shape, true);
        if (mesh.indices.size() != elements || mesh.indices != authored.indices || mesh.positions != authored.positions ||
            mesh.texcoords != authored.texcoords || mesh.surface_normals.size() != mesh.positions.size() ||
            mesh.surface_tangents.size() != mesh.positions.size() || !mesh.skin.empty())
            throw std::runtime_error("Park probe does not use the authored rigid geometry");
    };
    verify_mesh(proxy.cliff.mesh, "pCylinder2__mCliff", 96);
    verify_mesh(proxy.grass.mesh, "pCylinder2__mGrass", 432);
    const auto verify_controls = [](const auto& material) {
        return material.dielectric_f0 == .04f && material.metalness == 0.f && material.ambient == 1.5f;
    };
    if (!verify_controls(proxy.cliff.material) || !verify_controls(proxy.grass.material) ||
        proxy.grass.edge_exponent != 6.f || proxy.grass.normal_bias != .2f ||
        proxy.grass.uv_transform != std::array{std::array{1.f, 1.f, 0.f, 0.f}, std::array{.2f, .2f, 0.f, .8f}})
        throw std::runtime_error("Park probe lost the original material control values");
    const auto verify_texture = [](const Texture& texture, uint32_t width, uint32_t height, size_t levels,
                                  bool srgb, bool clamp, bool bc5_signed) {
        if (texture.width != width || texture.height != height || texture.rgba.size() != texture_payload_bytes(texture) ||
            texture.lower_mips.size() + 1 != levels || !valid_texture_mips(texture) || texture.srgb != srgb ||
            texture.clamp != clamp || texture.bc5_signed != bc5_signed || !texture.anisotropic_4x)
            throw std::runtime_error("Invalid Park probe texture or sampler properties");
    };
    verify_texture(proxy.cliff.albedo, 512, 512, 10, true, false, false);
    verify_texture(proxy.cliff.normal, 512, 512, 10, false, false, true);
    verify_texture(proxy.cliff.mix, 512, 512, 10, false, false, false);
    verify_texture(proxy.grass.normal, 256, 256, 9, false, false, true);
    verify_texture(proxy.grass.mix, 256, 256, 9, false, false, false);
    verify_texture(proxy.grass.gradation, 64, 96, 1, true, true, false);
    verify_texture(proxy.grass.edge_gradation, 32, 48, 6, true, true, false);
    // Expected FNV-1a across all authored levels, independently untiled from FldUnit.
    const auto digest = [](const Texture& texture) {
        uint64_t hash = 14695981039346656037ull;
        const auto update = [&](std::span<const uint8_t> bytes) {
            for (const auto byte : bytes) hash = (hash ^ byte) * 1099511628211ull;
        };
        update(texture.rgba);
        for (const auto& mip : texture.lower_mips) update(mip);
        return hash;
    };
    if (digest(proxy.cliff.normal) != 0xa1de60835574f53full ||
        digest(proxy.grass.normal) != 0xef526834f2c2b13full || digest(proxy.grass.mix) != 0xb5021bf39cb15e0eull ||
        digest(proxy.grass.gradation) != 0x6645a9ee3ee2df43ull ||
        digest(proxy.grass.edge_gradation) != 0xa13842c56f5bb0d7ull)
        throw std::runtime_error("Park probe texture bytes differ from the original FldUnit inputs");
    bool distinct_blue = false;
    const auto cliff_alpha = [&](std::span<const uint8_t> rgba) {
        for (size_t i = 3; i < rgba.size(); i += 4) {
            if (rgba[i] != rgba[i - 1]) return false;
            distinct_blue |= rgba[i] != 255;
        }
        return true;
    };
    if (!cliff_alpha(proxy.cliff.mix.rgba) || !std::ranges::all_of(proxy.cliff.mix.lower_mips, cliff_alpha) ||
        !distinct_blue)
        throw std::runtime_error("Park probe lost the cliff Mix blue-to-alpha mapping");
    try {
        (void)source.probe_terrain(source);
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("Park probe accepted a different texture archive");
}

void check_park_surface_inputs(const std::filesystem::path& romfs) {
    using namespace native_scene;
    struct Fixture {
        std::string_view archive, model, shape;
        uint32_t normal_width, mix_width, roughness_channel;
        bool flip_backface_normal, mix_alpha_is_blue;
        std::span<const uint64_t> mip_hashes;
    };
    // FNV-1a of row-major signed BC5 blocks from the original tiled BNTX levels.
    constexpr uint64_t facade[]{
        0xb60cb7ee57f9b1a5ull, 0x87d80f143fefbe04ull, 0xd2837a266ce688a7ull, 0xd1357d76d9856da3ull,
        0xa3a1748231e92e86ull, 0x1b40084b5115c7b9ull, 0xed774f96bb5eb7c4ull, 0x55acb364aa08e64cull,
        0x8370d3288562d6d4ull, 0x8571d3ebf5895d03ull, 0x5b07441e7da0c85full,
    };
    constexpr uint64_t leaf[]{
        0xd287d9109d790652ull, 0x85dea7a6ec5cb2a4ull, 0x015975d9f7fe2ac6ull, 0xd5b1eee41f954abfull,
        0x0b86146578b0f7a7ull, 0xb978ae138440c977ull, 0x26ce1c5bdf26183full, 0x88201fb960ff6465ull,
    };
    constexpr uint64_t garland[]{
        0xdc1b512f8992b47bull, 0xde66a9846370c608ull, 0x847d2f87a337baf5ull, 0x596a7c5e68564277ull,
        0x0648498a1842e3aeull, 0x122885983d40afd8ull, 0xabd0309a6bbb08c7ull, 0x7cd3dad58013c0ecull,
        0x790550fc486ff647ull,
    };
    constexpr uint64_t office_door[]{
        0x8b2a58c960df0421ull, 0x693e72fa483e7a2cull, 0x7192f60a3d86e94bull, 0xdfae76a247beaa68ull,
        0xd0351ae63d7d20d9ull, 0x6812979b48b920e4ull, 0x842226db450b841dull, 0x7bcf23a82d97aee5ull,
        0x3544d8492f0b2793ull, 0x50baa4e01a859e5dull,
    };
    constexpr uint64_t blue_alpha_leaf[]{
        0x843e918eb561e744ull, 0xf0377809ed41fc83ull, 0x3a4a09ea1f51385bull, 0x18316d85bdaf8049ull,
        0x51a89d1a01a480d0ull, 0x3c9c5021d0440585ull, 0xb96ccf7daf5509bfull, 0x88201fb960ff6465ull,
    };
    const Fixture fixtures[]{
        {"StrcOfficeA01", "StrcOfficeA01", "EntranceParts01_low__mWall", 1024, 512, 2, false, false, facade},
        {"StrcOfficeA01", "StrcOfficeA01Door0", "DoorL__mDoor", 512, 256, 2, false, false, office_door},
        {"EvtobjChristmasDecorations", "EvtobjChristmasDecorations", "Ball10_1__mLeaf", 128, 64, 3, true, false, leaf},
        {"EvtobjChristmasDecorations", "EvtobjChristmasDecorations", "Leaf3_1__mLeaf", 128, 64, 3, true, false, leaf},
        {"EvtobjChristmasGarland", "EvtobjChristmasGarland", "nukiL__mEvtobjChristmasGarland", 256, 256, 2, true, false, garland},
        {"FtrDoorOrnamentXmasWreath", "FtrDoorOrnamentXmasWreath", "BlueBall_low11__mLeaf", 128, 128, 3, true, true,
         blue_alpha_leaf},
    };
    const auto fingerprint = [](std::span<const uint8_t> bytes) {
        uint64_t value = 14695981039346656037ull;
        for (auto byte : bytes) value = (value ^ byte) * 1099511628211ull;
        return value;
    };
    for (const auto& entry : fixtures) {
        const GameAssetArchive archive(romfs, entry.archive);
        const auto input = archive.park_surface_inputs(entry.model, entry.shape);
        if (!input) throw std::runtime_error("Missing Park_UBER inputs for " + std::string(entry.shape));
        if (input->roughness_channel != entry.roughness_channel ||
            input->flip_backface_normal != entry.flip_backface_normal || input->basis.positions.empty() ||
            input->basis.indices.empty() || input->basis.positions.size() != input->basis.texcoords.size() ||
            input->basis.positions.size() != input->basis.surface_normals.size() ||
            input->basis.positions.size() != input->basis.surface_tangents.size() ||
            !input->normal.bc5_signed || input->mix.bc5_signed || input->normal.srgb || input->mix.srgb ||
            !input->normal.anisotropic_4x || !input->mix.anisotropic_4x ||
            input->normal.width != entry.normal_width || input->mix.width != entry.mix_width ||
            input->normal.lower_mips.size() != std::bit_width(entry.normal_width) - 1 ||
            input->mix.lower_mips.size() != std::bit_width(entry.mix_width) - 1 ||
            !valid_texture_mips(input->normal) || !valid_texture_mips(input->mix))
            throw std::runtime_error("Invalid Park_UBER inputs for " + std::string(entry.shape));
        const auto mip_hashes = entry.mip_hashes;
        const auto& normal = input->normal;
        if (mip_hashes.size() != normal.lower_mips.size() + 1 ||
            fingerprint(normal.rgba) != mip_hashes.front() ||
            !std::ranges::equal(normal.lower_mips, mip_hashes.subspan(1), {}, fingerprint))
            throw std::runtime_error("Park_UBER signed BC5 levels differ from authored blocks for " + std::string(entry.shape));
        auto invalid = normal;
        invalid.lower_mips.back().pop_back();
        if (valid_texture_mips(invalid))
            throw std::runtime_error("Truncated signed BC5 mip passed validation");
        bool has_nonwhite_blue = false;
        const auto matches_alpha = [&](std::span<const uint8_t> pixels) {
            for (size_t i = 3; i < pixels.size(); i += 4) {
                has_nonwhite_blue |= pixels[i - 1] != 255;
                if (pixels[i] != (entry.mix_alpha_is_blue ? pixels[i - 1] : uint8_t{255})) return false;
            }
            return true;
        };
        if (!matches_alpha(input->mix.rgba) || !std::ranges::all_of(input->mix.lower_mips, matches_alpha) ||
            (entry.mix_alpha_is_blue && !has_nonwhite_blue))
            throw std::runtime_error("Park_UBER Mix lost its authored alpha mapping");
    }
    const GameAssetArchive office(romfs, "StrcOfficeA01");
    if (office.park_surface_inputs("StrcOfficeA01", "FlagMain__mMyDesign"))
        throw std::runtime_error("Park_UBER surface maps were selected for a different shader contract");
    const GameAssetArchive plaza(romfs, "PlazaA01");
    if (plaza.park_surface_inputs("PlazaA01", "pPlane425__mPavement"))
        throw std::runtime_error("Park mode-zero input probe accepted the plaza's alternate diffuse mode");
}

bool matches_park_color(const native_scene::Texture& blocks, const native_scene::Texture& reference) {
    if (!blocks.bc1 || blocks.width != reference.width || blocks.height != reference.height ||
        !native_scene::valid_texture_encoding(blocks) ||
        blocks.rgba.size() != native_scene::texture_payload_bytes(blocks)) return false;
    std::vector<uint8_t> pixels(reference.rgba.size());
    nx::nvn::bc_decode(0x42, blocks.rgba.data(), blocks.width, blocks.height, 1, pixels.data());
    return pixels == reference.rgba;
}

void check_field_albedo_mips(const std::filesystem::path& romfs) {
    using namespace native_scene;
    constexpr std::pair<std::string_view, uint32_t> fixtures[]{{"StrcOfficeA01", 12}, {"StrcMuseumA01", 2}};
    for (const auto& [model, bones] : fixtures) {
        const GameAssetArchive archive(romfs, model);
        const auto plain = archive.field_model(model, bones, {}, {});
        const auto packed = archive.field_model(model, bones, {}, {}, 0, false, false, true);
        if (!plain || !packed || plain->scene.meshes.empty() || plain->scene.meshes.size() != packed->scene.meshes.size())
            throw std::runtime_error("Original field albedo changed the section roster");
        for (size_t i = 0; i < plain->scene.meshes.size(); ++i) {
            const auto& a = plain->scene.meshes[i];
            const auto& b = packed->scene.meshes[i];
            if (a.indices != b.indices || a.positions != b.positions || a.texcoords != b.texcoords ||
                a.alpha_cutoff != b.alpha_cutoff || a.alpha_blend != b.alpha_blend)
                throw std::runtime_error("Original field albedo changed section geometry");
        }
        const auto& a = plain->scene.textures.at(plain->scene.meshes.front().texture.value());
        const auto& b = packed->scene.textures.at(packed->scene.meshes.front().texture.value());
        if (a.bc1 || !a.lower_mips.empty() || !b.bc1 || b.srgb || b.clamp || b.clamp_v || b.repeat_v ||
            !b.anisotropic_4x || b.width != 1024 || b.height != 1024 ||
            b.lower_mips.size() != 10 || !valid_texture_mips(b))
            throw std::runtime_error("Incorrect original field albedo mip chain and sampler");
        std::vector<uint8_t> base(a.rgba.size());
        nx::nvn::bc_decode(0x42, b.rgba.data(), b.width, b.height, 1, base.data());
        if (base != a.rgba)
            throw std::runtime_error("Original field albedo base level differs from the RGBA fallback");
    }
}

void check_world_structure_albedo_mips(const std::filesystem::path& romfs) {
    using namespace native_scene;
    constexpr std::string_view rows[] {
        R"({"archive":"StrcAirPortA00","model":"StrcAirPortA00","shape":"Antenna__mWall","color":["StrcAirPortA00","mWall_Alb"],"opacity":null,"joints":0,"cutoff":null,"blend":false,"bindings":[]})",
        R"({"archive":"StrcMarketA01","model":"StrcMarketA01","shape":"Board1_low__mRoof","color":["StrcMarketA01","mRoof_Alb"],"opacity":null,"joints":0,"cutoff":null,"blend":false,"bindings":[]})",
    };
    GameWorldAssets plain(romfs), compressed(romfs, false, true);
    for (const auto row : rows) {
        auto recipe = read_world_recipe(row);
        const auto before = plain.decode(recipe), after = compressed.decode(recipe);
        const auto& a = before.meshes.at(0);
        const auto& b = after.meshes.at(0);
        const auto& original = before.textures.at(a.texture.value());
        const auto& packed = after.textures.at(b.texture.value());
        if (a.positions != b.positions || a.indices != b.indices || a.texcoords != b.texcoords ||
            original.bc1 || !original.lower_mips.empty() || !packed.bc1 || packed.srgb ||
            !packed.anisotropic_4x || packed.clamp || packed.repeat_v || packed.clamp_v ||
            packed.lower_mips.size() != 10 || !valid_texture_mips(packed))
            throw std::runtime_error("World structure did not retain original BC1 levels and geometry");
        std::vector<uint8_t> base(original.rgba.size());
        nx::nvn::bc_decode(0x42, packed.rgba.data(), packed.width, packed.height, 1, base.data());
        if (base != original.rgba)
            throw std::runtime_error("World structure BC1 base differs from its RGBA fallback");
        recipe.cutoff = .5f;
        const auto masked = compressed.decode(recipe);
        if (masked.textures.at(masked.meshes.front().texture.value()) != original)
            throw std::runtime_error("World structure texture cache mixed incompatible material formats");
    }
}

void check_park_facade_admission(const std::filesystem::path& romfs) {
    using namespace native_scene;
    constexpr std::string_view office = "StrcOfficeA01", facade = "EntranceParts01_low__mWall";
    const auto check_maps = [](const Scene& scene, const Mesh& mesh, const Texture& fallback) {
        const auto& material = mesh.park_surface;
        if (!material || material->roughness_channel != 2 || material->dielectric_f0 != .04f ||
            material->ambient != 1.5f || mesh.positions.size() != 2018 || mesh.indices.size() != 5730 ||
            mesh.surface_normals.size() != mesh.positions.size() || mesh.surface_tangents.size() != mesh.positions.size() ||
            !mesh.texture || material->albedo == *mesh.texture || scene.textures.at(*mesh.texture) != fallback)
            throw std::runtime_error("Resident Services facade lost its Park material or fallback draw");
        const auto& albedo = scene.textures.at(material->albedo);
        const auto& normal = scene.textures.at(material->normal);
        const auto& mix = scene.textures.at(material->mix);
        if (!albedo.srgb || !albedo.anisotropic_4x || !matches_park_color(albedo, fallback) || albedo.width != 1024 ||
            albedo.lower_mips.size() != 10 || !valid_texture_mips(albedo) ||
            !normal.bc5_signed || normal.srgb || !normal.anisotropic_4x || normal.width != 1024 ||
            normal.lower_mips.size() != 10 || !valid_texture_mips(normal) ||
            mix.srgb || !mix.bc1 || mix.bc5_signed || !mix.anisotropic_4x || mix.width != 512 ||
            mix.lower_mips.size() != 9 || !valid_texture_mips(mix))
            throw std::runtime_error("Resident Services facade lost its original Park texture chain");
    };

    const GameAssetArchive asset(romfs, office);
    const auto baseline = asset.field_model(office, 12, {}, {});
    const auto admitted = asset.field_model(office, 12, {}, {}, 0, true);
    if (!baseline || !admitted || baseline->scene.meshes.size() != admitted->scene.meshes.size() ||
        baseline->bindings.size() != admitted->bindings.size() ||
        !std::ranges::equal(baseline->bindings, admitted->bindings, [](const auto& a, const auto& b) {
            return a.bone == b.bone && a.inverse == b.inverse;
        })) throw std::runtime_error("Park facade changed the field asset layout");
    size_t park_sections = 0;
    for (size_t i = 0; i < admitted->scene.meshes.size(); ++i) {
        const auto& original = baseline->scene.meshes[i];
        const auto& mesh = admitted->scene.meshes[i];
        const auto& fallback = baseline->scene.textures.at(original.texture.value());
        if (original.park_surface || original.positions != mesh.positions || original.indices != mesh.indices ||
            original.skin != mesh.skin || original.joint_count != mesh.joint_count ||
            fallback != admitted->scene.textures.at(mesh.texture.value()))
            throw std::runtime_error("Park facade changed the original field geometry, palette or texture");
        if (mesh.indices.size() != 5730) continue;
        ++park_sections;
        check_maps(admitted->scene, mesh, fallback);
        if (!mesh.joint_count || mesh.skin.size() != mesh.positions.size() ||
            !std::ranges::all_of(mesh.skin, [](const SkinInfluence& influence) {
                return influence.joints[0] == 9 && influence.weights == std::array<uint8_t, 4>{255, 0, 0, 0};
            })) throw std::runtime_error("Park facade lost its original rigid palette attachment");
    }
    if (park_sections != 1) throw std::runtime_error("Park admission selected the wrong field sections");

    const WorldMeshRecipe recipe{
        .archive = std::string(office), .model = std::string(office), .shape = std::string(facade),
        .material = {.color = WorldTextureSource{std::string(office), "mWall_Alb"}},
    };
    GameWorldAssets world_assets(romfs, true);
    const auto world = world_assets.decode(recipe);
    const auto disabled = GameWorldAssets(romfs).decode(recipe);
    if (world.meshes.size() != 1 || disabled.meshes.size() != 1 || disabled.textures.size() != 1 ||
        world.textures.size() != 4 || disabled.meshes.front().park_surface ||
        disabled.meshes.front().positions != world.meshes.front().positions ||
        disabled.meshes.front().indices != world.meshes.front().indices)
        throw std::runtime_error("Park admission changed the world facade fallback draw");
    check_maps(world, world.meshes.front(), disabled.textures.front());
    auto unsupported = recipe;
    unsupported.faces = WorldFaces::both;
    if (world_assets.decode(unsupported).meshes.front().park_surface)
        throw std::runtime_error("Park admission accepted a two-sided world recipe");
    unsupported = recipe;
    unsupported.cutoff = .5f;
    if (world_assets.decode(unsupported).meshes.front().park_surface)
        throw std::runtime_error("Park admission accepted an alpha-cutout world recipe");
    unsupported = recipe;
    unsupported.material.color->name = "mRoof_Alb";
    if (world_assets.decode(unsupported).meshes.front().park_surface)
        throw std::runtime_error("Park admission accepted an overridden facade albedo");
}

void check_common_park_exteriors(const std::filesystem::path& romfs) {
    using namespace native_scene;
    const auto check = [](const Scene& enabled, const Scene& fallback, size_t mesh_index, std::string_view model) {
        const auto& mesh = enabled.meshes.at(mesh_index);
        const auto& original = fallback.meshes.at(mesh_index);
        if (!mesh.park_surface || original.park_surface || !mesh.texture || !original.texture ||
            enabled.textures.at(*mesh.texture) != fallback.textures.at(*original.texture) ||
            original.positions != mesh.positions || original.texcoords != mesh.texcoords ||
            original.indices != mesh.indices || original.skin != mesh.skin || original.joint_count != mesh.joint_count ||
            mesh.surface_normals.size() != mesh.positions.size() || mesh.surface_tangents.size() != mesh.positions.size())
            throw std::runtime_error("Park exterior admission changed the fallback draw for " + std::string(model));
        const auto& material = *mesh.park_surface;
        const auto& albedo = enabled.textures.at(material.albedo);
        const auto& normal = enabled.textures.at(material.normal);
        const auto& mix = enabled.textures.at(material.mix);
        if (material.albedo == *mesh.texture || material.roughness_channel != 2 || material.dielectric_f0 != .04f ||
            material.ambient != 1.5f || !albedo.srgb || albedo.bc5_signed || !normal.bc5_signed || normal.srgb ||
            mix.srgb || !mix.bc1 || mix.bc5_signed || !matches_park_color(albedo, fallback.textures.at(*original.texture)))
            throw std::runtime_error("Park exterior lost its original map types");
        for (const auto* map : {&albedo, &normal, &mix}) {
            const auto levels = std::bit_width(std::max(map->width, map->height));
            if (!map->anisotropic_4x || map->lower_mips.size() + 1 != levels || !valid_texture_mips(*map))
                throw std::runtime_error("Park exterior lost an authored mip level");
        }
    };

    for (const auto house : {"HouseWallPA00StandardA", "HouseRoofPA00StandardA"}) {
        const GameAssetArchive archive(romfs, house);
        const auto fallback = archive.house_exterior(house, 1, 0);
        const auto enabled = archive.house_exterior(house, 1, 0, true);
        if (enabled.meshes.size() != fallback.meshes.size() || enabled.textures.size() != fallback.textures.size() + 3 ||
            std::ranges::any_of(enabled.meshes | std::views::drop(1), [](const Mesh& mesh) { return mesh.park_surface.has_value(); }))
            throw std::runtime_error("Park house shell admission changed specialty sections");
        check(enabled, fallback, 0, house);
    }

    constexpr auto museum = "StrcMuseumA01";
    const WorldMeshRecipe wall{
        .archive = museum, .model = museum, .shape = "BaseL1__mWall",
        .material = {.color = WorldTextureSource{museum, "mWall_Alb"}},
    };
    GameWorldAssets world(romfs, true);
    check(world.decode(wall), GameWorldAssets(romfs).decode(wall), 0, museum);
    auto substituted = wall;
    substituted.material.color->name = "mRoofPaving_Alb";
    if (world.decode(substituted).meshes.front().park_surface)
        throw std::runtime_error("Park exterior admission accepted a different material's albedo");

    constexpr auto office = "StrcOfficeA01";
    const GameAssetArchive archive(romfs, office);
    const auto fallback = archive.field_model(office, 12, {}, {});
    const auto enabled = archive.field_model(office, 12, {}, {}, 0, true);
    if (!fallback || !enabled || enabled->scene.meshes.size() != fallback->scene.meshes.size() ||
        enabled->scene.textures.size() != fallback->scene.textures.size() + 6)
        throw std::runtime_error("Park field admission changed exterior assembly");
    const auto roof = std::ranges::find_if(enabled->scene.meshes, [](const Mesh& mesh) { return mesh.indices.size() == 8961; });
    if (roof == enabled->scene.meshes.end())
        throw std::runtime_error("Park field assembly lost the Resident Services roof");
    check(enabled->scene, fallback->scene, static_cast<size_t>(roof - enabled->scene.meshes.begin()), office);
}

void check_room_projection_texture(const std::filesystem::path& romfs) {
    constexpr std::array<uint64_t, 12> original_mips{
        0xe78fd53b733b1cb6, 0x9d0b5f02d5940c77, 0x5e0c231d3e34704e, 0x2a0f6b3a73f35e5a,
        0xaed7c359172da948, 0x8a2248078a493cd1, 0x1a5e7de5b0fc49d1, 0x0d3801c82db0b9ba,
        0xc42106b949d70f11, 0x35691e91a3e3e316, 0x18dea49ef2165f90, 0xb4d542ed9ea157cb,
    };
    const auto mask = native_scene::read_indoor_projection_texture(romfs);
    if (!mask.bc4 || mask.srgb || mask.clamp || mask.width != 2048 || mask.height != 2048 ||
        mask.lower_mips.size() + 1 != original_mips.size() || !native_scene::valid_texture_mips(mask))
        throw std::runtime_error("Indoor projection lost its original BC4 layout or mip chain");
    const auto fingerprint = [](std::span<const uint8_t> bytes) {
        uint64_t hash = 14695981039346656037ull;
        for (const auto byte : bytes) hash = (hash ^ byte) * 1099511628211ull;
        return hash;
    };
    if (fingerprint(mask.rgba) != original_mips.front())
        throw std::runtime_error("Indoor projection base level differs from original texels");
    for (size_t i = 0; i < mask.lower_mips.size(); ++i)
        if (fingerprint(mask.lower_mips[i]) != original_mips[i + 1])
            throw std::runtime_error("Indoor projection mip differs from original texels");
}

void require_greenhouse_grass(bool value, std::string_view message) {
    if (!value) throw std::runtime_error(std::string(message));
}

uint64_t greenhouse_texture_fingerprint(const native_scene::Texture& texture) {
    uint64_t hash = 14695981039346656037ull;
    const auto mix = [&](std::span<const uint8_t> bytes) {
        for (const uint8_t byte : bytes) hash = (hash ^ byte) * 1099511628211ull;
    };
    mix(texture.rgba);
    for (const auto& level : texture.lower_mips) mix(level);
    return hash;
}

struct GreenhouseShape {uint32_t ordinal, triangles;};

void check_greenhouse_grass_model(const native_scene::GameAssetArchive& archive, std::string_view name,
                 std::array<GreenhouseShape, 2> shapes) {
    const uint32_t mask = (1u << shapes[0].ordinal) | (1u << shapes[1].ordinal);
    const auto decoded = archive.field_model(name, 1, {}, {}, mask, false, true);
    require_greenhouse_grass(decoded && decoded->scene.meshes.size() == 2 && decoded->scene.textures.size() == 4,
            "did not decode both authored meshes with shared texture slots");
    const auto& textures = decoded->scene.textures;
    const auto& normal = textures[0];
    const auto& mix = textures[1];
    const auto& gradation = textures[2];
    const auto& edge = textures[3];
    require_greenhouse_grass(normal.bc5_signed && !normal.clamp && !normal.srgb && normal.width == 256 && normal.height == 256 &&
            normal.lower_mips.size() == 8 && mix.bc7 && !mix.clamp && !mix.srgb && mix.width == 256 &&
            mix.height == 256 && mix.lower_mips.size() == 8 && gradation.srgb && gradation.clamp &&
            gradation.width == 64 && gradation.height == 48 && gradation.lower_mips.empty() &&
            edge.srgb && edge.clamp && edge.width == 32 && edge.height == 48 && edge.lower_mips.empty(),
            "authored sampler or BNTX format changed");
    constexpr std::array<uint64_t, 4> hashes{0xef526834f2c2b13f, 0xaf2fa36f454ad101,
                                             0xf9a97e4f115be18d, 0x8ea611263e4fe725};
    for (uint32_t i = 0; i < hashes.size(); ++i) {
        const auto& source = decoded->scene.textures[i];
        require_greenhouse_grass(source.anisotropic_4x && source.rgba.size() == texture_payload_bytes(source) &&
                valid_texture_encoding(source) && valid_texture_mips(source) && greenhouse_texture_fingerprint(source) == hashes[i],
                "original texture bytes or authored lower mips changed");
    }
    for (uint32_t i = 0; i < shapes.size(); ++i) {
        const auto& mesh = decoded->scene.meshes[i];
        require_greenhouse_grass(mesh.park_grass && mesh.front_faces_only && !mesh.alpha_blend && !mesh.alpha_cutoff && !mesh.texture &&
                mesh.positions.size() == mesh.surface_normals.size() && !mesh.positions.empty() &&
                mesh.indices.size() == shapes[i].triangles * 3 && mesh.texcoords.empty() && mesh.surface_tangents.size() == mesh.positions.size() &&
                mesh.skin.empty() && valid_vertex_coverage(mesh), "authored rigid geometry, normals or raster state changed");
        const auto& grass = *mesh.park_grass;
        require_greenhouse_grass(grass.normal == 0 && grass.mix == 1 && grass.gradation == 2 && grass.edge_gradation == 3 &&
                grass.uv_transform[0] == std::array{1.f, 1.f, 0.f, 0.f} &&
                grass.uv_transform[1] == std::array{.2f, .2f, 0.f, .8f} &&
                grass.edge_exponent == 6.f && grass.normal_bias == .2f && grass.dielectric_f0 == .04f &&
                grass.metalness == 0.f && grass.environment_response == 1.f && grass.inside_ao_multiply == .5f &&
                grass.edge_width == 4.7f && grass.edge_specular_width == 4.f && grass.edge_specular_intensity == .015f,
                "original Park grass material parameters changed");
        const auto one = archive.field_model(name, 1, {}, {}, 1u << shapes[i].ordinal, false, true);
        require_greenhouse_grass(one && one->scene.meshes.size() == 1 && one->scene.meshes[0].indices == mesh.indices,
                "shape visibility did not select the expected authored section");
    }
    const auto room = archive.field_model(name, 1, {}, {}, mask | 1u, false, true);
    require_greenhouse_grass(room && room->scene.meshes.size() == 3 && room->scene.meshes[0].texture &&
            room->scene.meshes[1].park_grass && *room->scene.meshes[0].texture < room->scene.meshes[1].park_grass->normal,
            "ordinary room geometry and grass lost their authored order or texture ownership");
}

void check_greenhouse_grass(const std::filesystem::path& romfs) {
    const native_scene::GameAssetArchive greenhouse(romfs, "IdrMuseumInsect_0");
    check_greenhouse_grass_model(greenhouse, "IdrMuseumInsect_0", {GreenhouseShape{5, 5414}, GreenhouseShape{17, 85}});
    check_greenhouse_grass_model(greenhouse, "IdrMuseumInsect0DV01", {GreenhouseShape{2, 685}, GreenhouseShape{6, 633}});
    const native_scene::GameAssetArchive wrong_room(romfs, "IdrMuseumInsect_1");
    require_greenhouse_grass(!wrong_room.field_model("IdrMuseumInsect0DV01", 1, {}, {}, 0x44, false, true),
                              "wrong original archive accepted greenhouse grass");
    const auto legacy = greenhouse.field_model("IdrMuseumInsect_0", 1, {}, {}, 1u | (1u << 5), true);
    require_greenhouse_grass(legacy && legacy->scene.meshes.size() == 1 && !legacy->scene.meshes[0].park_grass,
                              "greenhouse preview became active without the explicit admission flag");
}

void check_museum_water(const std::filesystem::path& romfs) {
    constexpr std::string_view aquarium = "IdrMuseumFish2Water00", greenhouse = "IdrMuseumInsect0Water00";
    struct Fixture {
        std::string_view archive, model;
        uint32_t mask, rejected, sections;
        float refraction;
    };
    constexpr Fixture fixtures[]{
        {"IdrMuseumFish_2", aquarium, 0x19, 0x02, 3, 0.003f},
        {"IdrMuseumInsect_0", greenhouse, 0x02, 0x01, 1, 0.f},
    };
    for (const auto& [archive, model, mask, rejected, sections, refraction] : fixtures) {
        const native_scene::GameAssetArchive source(romfs, archive);
        const auto water = source.field_model(model, 1, {}, {}, mask);
        if (!water || water->scene.meshes.size() != sections || water->scene.textures.size() != 2 ||
            source.field_model(model, 1, {}, {}, rejected))
            throw std::runtime_error("The museum water path lost its authored section selection");
        for (const auto& texture : water->scene.textures)
            if (!texture.bc5_signed || texture.srgb || texture.clamp || texture.lower_mips.size() < 7)
                throw std::runtime_error("Museum water lost the signed repeating normal mip chain");
        for (const auto& mesh : water->scene.meshes)
            if (!mesh.texture || !mesh.museum_water || !mesh.front_faces_only || !native_scene::valid_vertex_coverage(mesh) ||
                mesh.museum_water->refraction != refraction ||
                mesh.museum_water->second_normal == *mesh.texture)
                throw std::runtime_error("Museum water lost the separate authored normals or refraction");
    }
}

void check_museum_room_color_pass(const std::filesystem::path& romfs) {
    using native_scene::GameAssetArchive;
    struct Fixture {
        std::string_view archive, model;
        uint32_t reflection_shape;
    };
    constexpr Fixture lobbies[]{
        {"IdrMuseumEnt02", "IdrMuseumEnt02R0Structure00", 3},
        {"IdrMuseumEnt03", "IdrMuseumEnt03R0Structure00", 4},
    };
    for (const auto& [archive, model, reflection_shape] : lobbies) {
        const GameAssetArchive source(romfs, archive);
        const auto stair = source.field_model(model, 1, {}, {}, 1u);
        if (!stair || stair->scene.meshes.size() != 1 || !stair->scene.meshes.front().front_faces_only)
            throw std::runtime_error("The museum color pass lost the original one-sided stair");
        if (source.field_model(model, 1, {}, {}, 1u << reflection_shape))
            throw std::runtime_error("The museum color pass drew the reflection-only divider");
    }
}

void check_museum_lobby_materials(const std::filesystem::path& romfs) {
    using namespace native_scene;
    struct Fixture {
        std::string_view archive, model;
        uint32_t mask;
        uint32_t side;
        size_t sections;
        bool bc7_mix;
        uint64_t vertex_color_hash{};
        bool repeat_skylight{};
    };
    constexpr Fixture surfaces[]{
        {"IdrMuseumEnt01", "IdrMuseumEnt01", 1u << 6, 512, 1, true},
        {"IdrMuseumEnt02", "IdrMuseumEnt02", 1u << 10, 256, 1, false},
        {"IdrMuseumEnt02", "IdrMuseumEnt02", (1u << 2) | (1u << 8), 512, 2, true},
        {"IdrMuseumEnt02", "IdrMuseumEnt02R0Structure00", 1u, 512, 1, false},
        {"IdrMuseumEnt03", "IdrMuseumEnt03", 1u << 11, 256, 1, false},
        {"IdrMuseumEnt03", "IdrMuseumEnt03R0Structure00", 1u, 512, 1, false},
        {"IdrMuseumEnt01", "IdrMuseumEnt01", 1u << 1, 512, 1, false, 0x0efaea3087457639ull},
        {"IdrMuseumEnt01", "IdrMuseumEnt01R0Structure00", 1u << 2, 2048, 1, false, 0xbf6c235199d87b9aull},
        {"IdrMuseumEnt02", "IdrMuseumEnt02", 1u << 1, 512, 1, false, 0xef8447524bf36d2eull},
        {"IdrMuseumEnt02", "IdrMuseumEnt02R0Structure00", 1u << 2, 2048, 1, false, 0x41c048d460dd4fd4ull},
        {"IdrMuseumEnt03", "IdrMuseumEnt03", 1u << 2, 512, 1, false, 0xef8447524bf36d2eull},
        {"IdrMuseumEnt03", "IdrMuseumEnt03R0Structure00", 1u << 1, 512, 1, false, 0xaa63d469aa7c7ae2ull, true},
        {"IdrMuseumEnt03", "IdrMuseumEnt03R0Structure00", 1u << 3, 2048, 1, false, 0xee0e8c006f7da682ull},
    };
    for (const auto& [archive, model, mask, side, sections, bc7_mix, color_hash, repeat_skylight] : surfaces) {
        const GameAssetArchive source(romfs, archive);
        const auto plain = source.field_model(model, 1, {}, {}, mask);
        const auto decoded = source.field_model(model, 1, {}, {}, mask, true);
        const bool projected = color_hash != 0;
        if (!decoded || !plain || decoded->scene.meshes.size() != sections || plain->scene.meshes.size() != sections ||
            decoded->scene.textures.size() != plain->scene.textures.size() + 3 + size_t{projected})
            throw std::runtime_error("Wrong mapped section or shared material count for " + std::string(model) +
                                     " mask " + std::to_string(mask));
        for (size_t i = 0; i < sections; ++i) {
            const auto& mesh = decoded->scene.meshes[i];
            const auto& fallback = plain->scene.meshes[i];
            if (fallback.park_surface || !fallback.vertex_colors.empty() || !mesh.park_surface ||
                mesh.positions != fallback.positions ||
                mesh.indices != fallback.indices || mesh.texcoords != fallback.texcoords ||
                !mesh.front_faces_only || mesh.surface_normals.size() != mesh.positions.size() ||
                mesh.surface_tangents.size() != mesh.positions.size())
                throw std::runtime_error("The museum lobby changed placement or lost its authored surface basis");
            const auto& material = *mesh.park_surface;
            if (material.roughness_channel != 2 || material.indoor_roughness_scale != .9f ||
                material.indoor_probe_required == projected || material.dielectric_f0 != .04f || material.ambient != 1.5f ||
                material.indoor_environment_intensity != 1.f || material.indoor_skylight.has_value() != projected)
                throw std::runtime_error("The museum lobby lost an authored lighting control");
            const auto& color = decoded->scene.textures.at(material.albedo);
            const auto& normal = decoded->scene.textures.at(material.normal);
            const auto& mix = decoded->scene.textures.at(material.mix);
            if (!color.bc1 || !color.srgb || !normal.bc5_signed || normal.srgb || mix.bc7 != bc7_mix ||
                mix.bc1 == bc7_mix || mix.srgb)
                throw std::runtime_error("The museum lobby lost an authored texture format");
            for (const auto* map : {&color, &normal, &mix}) {
                if (!map->anisotropic_4x || map->clamp || map->clamp_v || map->width != side || map->height != side ||
                    map->lower_mips.size() + 1 != std::bit_width(side) || !valid_texture_mips(*map))
                    throw std::runtime_error("The museum lobby lost original map dimensions, sampler, or mip chain");
            }
            if (projected) {
                // Hash the raw authored UNORM8 vertex stream independently of the decoder.
                uint64_t hash = 14695981039346656037ull;
                for (const auto& vertex : mesh.vertex_colors)
                    for (const auto byte : vertex) hash = (hash ^ byte) * 1099511628211ull;
                const auto& [slot, uv] = *material.indoor_skylight;
                const auto& skylight = decoded->scene.textures.at(slot);
                constexpr std::array expected_uv{.008f, .008f, -.776f, -1.216f};
                for (size_t lane = 0; lane < uv.size(); ++lane)
                    if (std::abs(uv[lane] - expected_uv[lane]) > 1e-6f)
                        throw std::runtime_error("The museum lobby lost the authored Maya skylight projection");
                if (hash != color_hash || mesh.vertex_colors.size() != mesh.positions.size() || !skylight.bc1 ||
                    !skylight.srgb || !skylight.anisotropic_4x || skylight.clamp == repeat_skylight || skylight.clamp_v ||
                    skylight.width != 1024 || skylight.height != 1024 || skylight.lower_mips.size() != 10 ||
                    !valid_texture_mips(skylight))
                    throw std::runtime_error("The museum lobby lost authored skylight texels or vertex colors");
            } else if (!mesh.vertex_colors.empty()) {
                throw std::runtime_error("The museum lobby admitted unnecessary vertex colors");
            }
        }
    }

    const GameAssetArchive source(romfs, "IdrMuseumEnt02");
    const auto masonry = source.field_model("IdrMuseumEnt02", 1, {}, {}, (1u << 4) | (1u << 5) | (1u << 6), true);
    if (!masonry || masonry->scene.meshes.size() != 3)
        throw std::runtime_error("The museum lobby lost its brick surfaces");
    for (const auto& mesh : masonry->scene.meshes) {
        if (!mesh.park_surface || !mesh.park_surface->indoor_light_mask || mesh.park_surface->indoor_skylight ||
            mesh.indoor_light_uv.size() != mesh.positions.size() ||
            !std::ranges::any_of(mesh.indoor_light_uv, [](const auto& uv) {
                return (uv[0] & 0x8000) || (uv[1] & 0x8000) || uv[0] > 0x3c00 || uv[1] > 0x3c00;
            }))
            throw std::runtime_error("The museum brick lost its repeating original secondary UVs");
        const auto& mix = masonry->scene.textures.at(mesh.park_surface->mix);
        if (!mix.bc7 || mix.srgb || mix.clamp || mix.clamp_v || !valid_texture_mips(mix))
            throw std::runtime_error("The museum brick lost its original Mix alpha and sampler");
    }
}

void check_common_park_furniture(const std::filesystem::path& romfs) {
    using namespace native_scene;
    struct Fixture {
        const char* model;
        const char* shape;
        std::string_view body, fabric;
        uint32_t width, height, mix_width, mix_height;
        size_t indices;
    };
    constexpr Fixture fixtures[]{
        {"FtrRadioExercise", "radiobase__mBody", {}, {}, 768, 384, 512, 256, 3489},
        {"FtrBenchJapan", "wood_low__mBody", {}, "FtrBenchJapanReFabric0", 384, 384, 256, 256, 624},
        {"FtrGardenrock", "rock__mBody", {}, {}, 384, 384, 256, 256, 1800},
        {"FtrGardenrockMoss", "FtrGardenrockMoss__mBody", {}, {}, 480, 480, 320, 320, 2742},
        {"FtrGardenrockTall", "rock__mBody", {}, {}, 384, 384, 256, 256, 2430},
        {"FtrStoneChair", "Chair_low__mBody", {}, {}, 576, 576, 256, 256, 798},
        {"FtrStoneTable", "TablePillar_low__mBody", {}, {}, 768, 768, 512, 512, 3930},
        {"FtrWorkbenchS", "hammer_low__mBody", "FtrWorkbenchSReBody0", {}, 288, 288, 192, 192, 1728},
    };
    for (const auto& fixture : fixtures) {
        const GameAssetArchive archive(romfs, fixture.model);
        const auto fallback = archive.furniture(fixture.model, 1, {fixture.body}, {fixture.fabric});
        std::vector<std::string> variants_opened;
        const auto enabled = archive.furniture(fixture.model, 1, {fixture.body}, {fixture.fabric}, true,
            [&](std::string_view name) {
                variants_opened.emplace_back(name);
                return GameAssetArchive(romfs, name);
            });
        std::vector<std::string> expected_opens;
        if (!fixture.body.empty()) expected_opens.emplace_back(fixture.body);
        if (!fixture.fabric.empty()) expected_opens.emplace_back(fixture.fabric);
        if (variants_opened != expected_opens)
            throw std::runtime_error(std::string("Park furniture bypassed the remake archive lookup for ") + fixture.model);
        if (!enabled || !fallback || enabled->scene.meshes.size() != fallback->scene.meshes.size() ||
            enabled->scene.textures.size() != fallback->scene.textures.size() + 3 ||
            enabled->variants[0] != fixture.body ||
            enabled->variants[1] != fixture.fabric || enabled->variants != fallback->variants)
            throw std::runtime_error(std::string("Park furniture changed the assembly or recolor for ") + fixture.model);
        const auto geometry = archive.mesh(fixture.model, fixture.shape, true);
        size_t admitted = 0;
        for (size_t i = 0; i < enabled->scene.meshes.size(); ++i) {
            const auto& mesh = enabled->scene.meshes[i];
            const auto& base = fallback->scene.meshes[i];
            if (base.park_surface || !mesh.texture || !base.texture || mesh.positions != base.positions ||
                mesh.indices != base.indices || mesh.texcoords != base.texcoords || mesh.skin != base.skin ||
                enabled->scene.textures.at(*mesh.texture) != fallback->scene.textures.at(*base.texture))
                throw std::runtime_error("Park furniture changed fallback geometry, texture, or skin");
            if (!mesh.park_surface) continue;
            ++admitted;
            const auto& material = *mesh.park_surface;
            const auto& albedo = enabled->scene.textures.at(material.albedo);
            const auto& normal = enabled->scene.textures.at(material.normal);
            const auto& mix = enabled->scene.textures.at(material.mix);
            if (mesh.positions != geometry.positions || mesh.indices != geometry.indices || mesh.indices.size() != fixture.indices ||
                mesh.texcoords != geometry.texcoords || !mesh.skin.empty() ||
                mesh.surface_normals.size() != mesh.positions.size() || mesh.surface_tangents.size() != mesh.positions.size() ||
                material.roughness_channel != 2 || material.probe_roughness_floor != .55f || material.grazing_diffuse ||
                material.dielectric_f0 != .04f || !albedo.bc1 || !albedo.srgb || !normal.bc5_signed ||
                normal.srgb || !mix.bc1 || mix.srgb || albedo.width != fixture.width || albedo.height != fixture.height ||
                normal.width != fixture.width || normal.height != fixture.height || mix.width != fixture.mix_width ||
                mix.height != fixture.mix_height || !matches_park_color(albedo, fallback->scene.textures.at(*base.texture)))
                throw std::runtime_error("Park furniture lost its authored geometry, maps or separate probe roughness floor");
            for (const auto* map : {&albedo, &normal, &mix}) {
                if (!map->anisotropic_4x || map->lower_mips.size() + 1 != std::bit_width(std::max(map->width, map->height)) ||
                    !valid_texture_mips(*map))
                    throw std::runtime_error("Park furniture lost the authored sampler or mip chain");
            }
        }
        if (admitted != 1) throw std::runtime_error("Park furniture did not isolate the verified opaque body");
    }

}

void check_skinned_park_furniture(const std::filesystem::path& romfs) {
    using namespace native_scene;
    constexpr uint32_t fan_bones[]{0, 1, 2}, cacao_bones[]{0, 2, 3, 4, 5, 6};
    constexpr uint32_t carousel_bones[]{0, 1, 2, 3, 4, 5, 6, 0, 1};
    struct Fixture {
        std::string_view model, remake;
        uint32_t bones;
        std::span<const uint32_t> bindings;
        std::array<std::string_view, 2> shapes;
        std::array<size_t, 2> indices;
        std::array<uint32_t, 2> joint_slots;
        bool park_rotor;
    };
    const Fixture fixtures[]{
        {"FtrFanRetro", "FtrFanRetroReBody0", 3, fan_bones, {"Feather_low__mReBody", "guard_low__mGuard"},
         {2658, 936}, {0b111, 0b10}, true},
        {"FtrFanRetro", "FtrFanRetroReBody2", 3, fan_bones, {"Feather_low__mReBody", "guard_low__mGuard"},
         {2658, 936}, {0b111, 0b10}, true},
        {"FtrPlantCacao", {}, 7, cacao_bones, {"HempBag_low__mBody", "Leaf00_low__mPlant"},
         {2310, 1260}, {0b110001, 0b1111}, true},
        {"Ftr8fairMerrygoround", "Ftr8fairMerrygoroundReBody0", 7, carousel_bones, {"Base01_low__mReBody", "Light_low__mLight"},
         {30252, 1548}, {0b1111111, 0b110000000}, false},
    };
    for (const auto& fixture : fixtures) {
        const GameAssetArchive archive(romfs, fixture.model);
        const auto fallback = archive.furniture(fixture.model, fixture.bones, {fixture.remake}, {});
        const auto enabled = archive.furniture(fixture.model, fixture.bones, {fixture.remake}, {}, true);
        if (!fallback || !enabled || fallback->scene.meshes.size() != fixture.shapes.size() ||
            enabled->scene.meshes.size() != fixture.shapes.size() || enabled->variants[0] != fixture.remake ||
            enabled->variants != fallback->variants ||
            enabled->scene.textures.size() != fallback->scene.textures.size() + (fixture.park_rotor ? 3 : 0) ||
            !std::ranges::equal(fixture.bindings, fallback->bindings, {}, std::identity{}, &GameSkinBinding::bone) ||
            !std::ranges::equal(enabled->bindings, fallback->bindings, [](const auto& a, const auto& b) {
                return a.bone == b.bone && a.inverse == b.inverse;
            })) throw std::runtime_error(std::string("Animated furniture lost its authored palette or materials: ") +
                                        std::string(fixture.model));

        for (size_t part = 0; part < fixture.shapes.size(); ++part) {
            const auto& original = fallback->scene.meshes[part];
            const auto& mesh = enabled->scene.meshes[part];
            const auto geometry = archive.mesh(fixture.model, fixture.shapes[part], true);
            if (!original.texture || !mesh.texture || original.park_surface ||
                mesh.park_surface.has_value() != (part == 0 && fixture.park_rotor) ||
                mesh.indices.size() != fixture.indices[part] || mesh.indices != geometry.indices ||
                mesh.positions != geometry.positions || mesh.texcoords != geometry.texcoords ||
                mesh.positions != original.positions || mesh.indices != original.indices || mesh.texcoords != original.texcoords ||
                mesh.joint_count != fixture.bindings.size() || mesh.skin.size() != mesh.positions.size() ||
                mesh.joint_count != original.joint_count || mesh.skin != original.skin || mesh.alpha_blend ||
                mesh.alpha_cutoff != original.alpha_cutoff || mesh.front_faces_only != original.front_faces_only ||
                (part == 1 && mesh.alpha_cutoff != .5f) ||
                enabled->scene.textures.at(*mesh.texture) != fallback->scene.textures.at(*original.texture))
                throw std::runtime_error("Animated furniture changed the original posed geometry or cutout coverage");

            uint32_t slots = 0;
            for (const auto& influence : mesh.skin)
                for (size_t i = 0; i < influence.weights.size(); ++i)
                    if (influence.weights[i]) slots |= uint32_t{1} << influence.joints[i];
            if (slots != fixture.joint_slots[part]) throw std::runtime_error("Animated furniture lost active joint slots");
            if (!mesh.park_surface) continue;

            const auto& material = *mesh.park_surface;
            const auto& albedo = enabled->scene.textures.at(material.albedo);
            const auto& normal = enabled->scene.textures.at(material.normal);
            const auto& mix = enabled->scene.textures.at(material.mix);
            if (mesh.surface_normals.size() != mesh.positions.size() || mesh.surface_tangents.size() != mesh.positions.size() ||
                material.roughness_channel != 2 || material.probe_roughness_floor != .55f ||
                !albedo.bc1 || !albedo.srgb || !normal.bc5_signed || normal.srgb || !mix.bc1 || mix.srgb ||
                !matches_park_color(albedo, fallback->scene.textures.at(*original.texture)) ||
                !albedo.anisotropic_4x || !normal.anisotropic_4x || !mix.anisotropic_4x ||
                !valid_texture_mips(albedo) || !valid_texture_mips(normal) || !valid_texture_mips(mix))
                throw std::runtime_error("Skinned Park furniture lost its authored surface inputs or selected recolor");
        }
    }
}

void check_held_umbrellas(const std::filesystem::path& romfs) {
    using namespace native_scene;
    constexpr std::pair<std::string_view, uint32_t> fixtures[] = {
        {"UmbrellaApple0", 11}, {"UmbrellaVinyl0", 11}, {"UmbrellaLeaf0", 9}, {"UmbrellaRainbow0", 11},
    };
    for (const auto& [name, bones] : fixtures) {
        const GameAssetArchive archive(romfs, name);
        const auto model = archive.held_tool(name, bones, 1, 0, 0, true);
        if (!model || model->scene.meshes.size() != 1 || model->bindings.empty())
            throw std::runtime_error(std::string(name) + " did not decode as a skinned held umbrella");
        const auto& mesh = model->scene.meshes.front();
        if (mesh.skin.empty() || !mesh.alpha_cutoff || mesh.alpha_blend || !mesh.texture ||
            model->scene.textures.at(*mesh.texture).lower_mips.size() != 7)
            throw std::runtime_error(std::string(name) + " lost its original opacity or mip chain");
        const auto actor = archive.actor_section({.kind = ActorAssetKind::attachment, .bones = bones, .shape = 0});
        if (!actor || actor->model.bindings.empty() || actor->model.scene.meshes.size() != 1 ||
            actor->material != "mUmbrella")
            throw std::runtime_error(std::string(name) + " did not decode as a villager attachment");
        const auto& canopy = actor->model.scene.meshes.front();
        if (canopy.positions != mesh.positions || canopy.skin != mesh.skin || canopy.alpha_cutoff != mesh.alpha_cutoff ||
            canopy.alpha_blend != mesh.alpha_blend || !canopy.texture ||
            actor->model.scene.textures.at(*canopy.texture).lower_mips.size() != 7)
            throw std::runtime_error(std::string(name) + " changed the authored villager canopy");
    }
    constexpr std::string_view custom = "UmbrellaStandardmydesign";
    const GameAssetArchive custom_archive(romfs, custom);
    if (custom_archive.held_tool(custom, 11, 1, 0, 0, true) ||
        custom_archive.actor_section({.kind = ActorAssetKind::attachment, .bones = 11, .shape = 0}))
        throw std::runtime_error("A custom umbrella drew its placeholder artwork");
}

void check_park_equipment_admission(const std::filesystem::path& romfs) {
    using namespace native_scene;
    struct Fixture {
        const char* archive;
        uint32_t bones;
        uint16_t tool_mask;
        uint64_t remake;
        std::string_view variant;
        ParkEquipmentProfile profile;
    };
    using Profile = ParkEquipmentProfile;
    constexpr Fixture fixtures[] {
        {"CapHatBaseball0", 1, 0, 0, {}, Profile::opaque_wearable},
        {"ShoesHighcutCute0", 15, 0, 0, {}, Profile::opaque_wearable},
        {"BagShoulderYumekawaUnicorn0", 10, 0, 0, {}, Profile::opaque_wearable},
        {"ToolStoneaxeWood", 2, 1, 0, {}, Profile::opaque_tool},
        {"ToolMagnifyingGlass", 2, 1, 0, {}, Profile::opaque_tool},
        {"ToolScoopFirst", 2, 1, 0x094c26d7ff807a1eull, "ToolScoopFirstReBody0", Profile::opaque_tool},
    };
    for (const auto& fixture : fixtures) {
        const GameAssetArchive archive(romfs, fixture.archive);
        const auto decode = [&](bool enabled) {
            if (fixture.tool_mask)
                return archive.held_tool(fixture.archive, fixture.bones, fixture.tool_mask, fixture.remake, 0, enabled);
            return archive.wearable(fixture.archive, fixture.bones, {}, enabled);
        };
        const auto original = decode(false);
        const auto mapped = decode(true);
        if (!original || !mapped || original->scene.meshes.size() != mapped->scene.meshes.size() ||
            original->attachment != mapped->attachment || original->variants != mapped->variants ||
            mapped->variants[0] != fixture.variant ||
            !std::ranges::equal(original->bindings, mapped->bindings, [](const auto& a, const auto& b) {
                return a.bone == b.bone && a.inverse == b.inverse;
            }))
            throw std::runtime_error(std::string("Park equipment changed the assembly for ") + fixture.archive);

        size_t admitted = 0;
        for (size_t i = 0; i < mapped->scene.meshes.size(); ++i) {
            const auto& base = original->scene.meshes[i];
            const auto& mesh = mapped->scene.meshes[i];
            if (base.park_surface || mesh.positions != base.positions || mesh.indices != base.indices ||
                mesh.texcoords != base.texcoords || mesh.skin != base.skin || mesh.joint_count != base.joint_count ||
                mesh.alpha_cutoff != base.alpha_cutoff || mesh.alpha_blend != base.alpha_blend ||
                mesh.front_faces_only != base.front_faces_only || !mesh.texture || !base.texture ||
                mapped->scene.textures.at(*mesh.texture) != original->scene.textures.at(*base.texture))
                throw std::runtime_error("Park equipment changed its fallback draw");
            if (!mesh.park_surface) continue;
            ++admitted;
            const auto& park = *mesh.park_surface;
            const auto& albedo = mapped->scene.textures.at(park.albedo);
            const auto& normal = mapped->scene.textures.at(park.normal);
            const auto& mix = mapped->scene.textures.at(park.mix);
            const bool wearable = fixture.profile == Profile::opaque_wearable;
            if (!park.equipment || park.equipment->profile != fixture.profile ||
                mesh.surface_normals.size() != mesh.positions.size() || mesh.surface_tangents.size() != mesh.positions.size() ||
                park.roughness_channel != (wearable ? 3u : 2u) || park.dielectric_f0 != (wearable ? .01f : .04f) ||
                !albedo.srgb || !normal.bc5_signed || normal.srgb || mix.srgb ||
                (wearable ? (!albedo.bc7 || !mix.bc7) : (!albedo.bc1 || !mix.bc1)))
                throw std::runtime_error(std::string("Park equipment lost authored maps for ") + fixture.archive);
            if (wearable && (park.equipment->edge_width != 1.f || park.equipment->edge_coordinate_brightness != 1.f ||
                             park.equipment->edge_specular_width != 5.f || park.equipment->edge_specular_intensity != .1f))
                throw std::runtime_error("Park wearables lost the authored edge response");
            for (const auto* map : {&albedo, &normal, &mix}) {
                if (!map->clamp || !map->anisotropic_4x || map->clamp_v || map->repeat_v ||
                    map->lower_mips.size() + 1 != std::bit_width(std::max(map->width, map->height)) ||
                    !valid_texture_mips(*map))
                    throw std::runtime_error("Park equipment lost original clamp sampling or mips");
            }
        }
        if (!admitted) throw std::runtime_error(std::string("Park equipment profile rejected ") + fixture.archive);
    }

    const GameAssetArchive mask(romfs, "CapHatLuminousbandana1");
    const auto plain = mask.wearable("CapHatLuminousbandana1", 6, {});
    const auto opted_in = mask.wearable("CapHatLuminousbandana1", 6, {}, true);
    if (!plain || !opted_in || opted_in->scene.meshes.size() != 1 || plain->scene.meshes.size() != 1 ||
        !opted_in->scene.meshes.front().alpha_cutoff || opted_in->scene.meshes.front().park_surface ||
        opted_in->scene.meshes.front().alpha_cutoff != plain->scene.meshes.front().alpha_cutoff ||
        opted_in->scene.meshes.front().skin != plain->scene.meshes.front().skin ||
        opted_in->scene.textures != plain->scene.textures)
        throw std::runtime_error("Opaque Park equipment changed the masked headwear path");
}

void check_park_masked_garments(const std::filesystem::path& romfs) {
    using namespace native_scene;
    struct Fixture {
        const char* model;
        uint32_t bones;
        const char* material;
        const char* maps;
    };
    constexpr Fixture fixtures[]{
        {"PlayerTopsTopTshirtsH", 20, "mTops", "TopsTexTopTshirtsHHellofr0"},
        {"PlayerTopsTopYshirtsH", 20, "mTops", "TopsTexTopYshirtsHChina0"},
        {"PlayerTopsTopYshirtsH", 20, "mTops", "TopsTexTopYshirtsHChina1"},
        {"PlayerBottomsPantsNormal", 15, "mBottoms", "BottomsTexPantsNormalDenim1"},
    };
    std::vector<uint8_t> first_top_albedo;
    GameArchiveCache archives(romfs);
    for (const auto& fixture : fixtures) {
        const GameAssetArchive archive(romfs, fixture.model);
        const auto original = archive.garment(fixture.model, fixture.bones, fixture.material, fixture.maps);
        constexpr uint32_t loading_frame = 42;
        if (!archives.preload(fixture.maps, loading_frame))
            throw std::runtime_error("The observed resident garment archive did not preload");
        uint32_t reused_from = 0;
        const GameAssetArchive::ArchiveLookup lookup = [&](std::string_view name) { return archives.open(name, &reused_from); };
        const auto mapped = archive.garment(fixture.model, fixture.bones, fixture.material, fixture.maps, {}, true, lookup);
        if (reused_from != loading_frame || !original || !mapped || original->scene.meshes.size() != 1 ||
            mapped->scene.meshes.size() != 1 ||
            mapped->attachment != original->attachment || !std::ranges::equal(original->bindings, mapped->bindings,
                [](const auto& a, const auto& b) { return a.bone == b.bone && a.inverse == b.inverse; }))
            throw std::runtime_error(std::string("Park garment changed the assembly for ") + fixture.model);
        const auto& base = original->scene.meshes.front();
        const auto& mesh = mapped->scene.meshes.front();
        if (base.park_surface || !mesh.texture || !base.texture || mesh.positions != base.positions ||
            mesh.texcoords != base.texcoords || mesh.indices != base.indices || mesh.skin != base.skin ||
            mesh.joint_count != base.joint_count || mesh.front_faces_only || mesh.alpha_blend ||
            mesh.alpha_cutoff != .5f || mesh.alpha_cutoff != base.alpha_cutoff ||
            mapped->scene.textures.at(*mesh.texture) != original->scene.textures.at(*base.texture))
            throw std::runtime_error(std::string("Park garment changed the original cutout for ") + fixture.model);
        if (!mesh.park_surface || !mesh.park_surface->equipment || !mesh.park_surface->opacity)
            throw std::runtime_error(std::string("Park garment profile rejected ") + fixture.model);

        const auto& park = *mesh.park_surface;
        const auto& textures = mapped->scene.textures;
        const auto& albedo = textures.at(park.albedo);
        const auto& normal = textures.at(park.normal);
        const auto& mix = textures.at(park.mix);
        const auto& opacity = textures.at(*park.opacity);
        const auto& controls = *park.equipment;
        if (controls.profile != ParkEquipmentProfile::masked_wearable || controls.edge_width != 1.f ||
            controls.edge_coordinate_brightness != 1.f || controls.edge_specular_width != 5.f ||
            controls.edge_specular_intensity != .1f || park.roughness_channel != 3 || park.dielectric_f0 != .01f ||
            mesh.surface_normals.size() != mesh.positions.size() || mesh.surface_tangents.size() != mesh.positions.size() ||
            !albedo.bc7 || !albedo.srgb || !mix.bc7 || mix.srgb || !normal.bc5_signed ||
            opacity.srgb || texture_block_bytes(opacity) || opacity.width == albedo.width)
            throw std::runtime_error(std::string("Park garment lost the original map layout for ") + fixture.model);
        const auto& fallback = original->scene.textures.at(*base.texture);
        if (pack_garment_opacity(fallback, opacity) != fallback)
            throw std::runtime_error("Park garment changed the original opacity samples");
        for (const auto* map : {&albedo, &normal, &mix, &opacity}) {
            if (!map->clamp || !map->anisotropic_4x || map->clamp_v || map->repeat_v ||
                map->lower_mips.size() + 1 != std::bit_width(std::max(map->width, map->height)) ||
                !valid_texture_mips(*map))
                throw std::runtime_error("Park garment lost original clamp sampling or mips");
        }
        if (std::string_view(fixture.maps) == "TopsTexTopYshirtsHChina0")
            first_top_albedo = albedo.rgba;
        if (std::string_view(fixture.maps) == "TopsTexTopYshirtsHChina1" && albedo.rgba == first_top_albedo)
            throw std::runtime_error("Park garment lost the selected recolor");
    }

    constexpr std::string_view shirt = "PlayerTopsTopYshirtsmydesignN";
    constexpr std::string_view maps = "TopsTexTopYshirtsmydesignNNormal";
    const GameAssetArchive archive(romfs, shirt);
    std::array<uint8_t, 32 * 32 * 4> design;
    design.fill(255);
    const auto original = archive.garment(shirt, 18, "mTops", maps, design);
    const auto mapped = archive.garment(shirt, 18, "mTops", maps, design, true);
    if (!original || !mapped || mapped->scene.meshes.size() != 1 || mapped->scene.meshes.front().park_surface ||
        mapped->scene.textures != original->scene.textures)
        throw std::runtime_error("Park masked garments changed the custom design path");
}

void check_park_plaza_admission(const std::filesystem::path& romfs) {
    using namespace native_scene;
    constexpr auto plaza = "PlazaA01";
    const GameAssetArchive archive(romfs, plaza);
    const auto fallback = archive.field_model(plaza, 1, {}, {});
    const auto enabled = archive.field_model(plaza, 1, {}, {}, 0, true);
    if (!fallback || !enabled || fallback->scene.meshes.size() != 3 || enabled->scene.meshes.size() != 3 ||
        fallback->scene.textures.size() != 3 || enabled->scene.textures.size() != 12)
        throw std::runtime_error("Park paving admission changed the authored plaza assembly");
    constexpr uint32_t counts[]{855, 450, 6147};
    constexpr uint32_t widths[]{1536, 1024, 768};
    constexpr uint32_t heights[]{512, 1024, 768};
    for (size_t i = 0; i < enabled->scene.meshes.size(); ++i) {
        const auto& original = fallback->scene.meshes[i];
        const auto& mesh = enabled->scene.meshes[i];
        if (!mesh.park_surface || original.park_surface || mesh.positions != original.positions ||
            mesh.texcoords != original.texcoords || mesh.indices != original.indices || mesh.joint_count ||
            mesh.indices.size() != counts[i] || mesh.surface_normals.size() != mesh.positions.size() ||
            mesh.surface_tangents.size() != mesh.positions.size() || !mesh.texture || !original.texture ||
            enabled->scene.textures.at(*mesh.texture) != fallback->scene.textures.at(*original.texture))
            throw std::runtime_error("Park paving admission changed the fallback plaza draw");
        const auto& material = *mesh.park_surface;
        const auto& grazing = material.grazing_diffuse;
        if (material.roughness_channel != 2 || material.dielectric_f0 != .04f || !grazing ||
            grazing->first_color != std::array{.71f, .55f, .27f} ||
            grazing->second_color != std::array{.25f, .35f, .45f} ||
            grazing->exponent != 16.f || grazing->output_gain != 1.f)
            throw std::runtime_error("Park paving lost its original material parameters");
        const auto& color = enabled->scene.textures.at(material.albedo);
        const auto& normal = enabled->scene.textures.at(material.normal);
        const auto& mix = enabled->scene.textures.at(material.mix);
        if (!color.srgb || !matches_park_color(color, fallback->scene.textures.at(*original.texture)) ||
            !normal.bc5_signed || mix.srgb || mix.bc5_signed || !mix.bc1 ||
            color.width != widths[i] || color.height != heights[i] ||
            normal.width != widths[i] || normal.height != heights[i] ||
            mix.width != widths[i] / 2 || mix.height != heights[i] / 2)
            throw std::runtime_error("Park paving lost an authored map or rectangular extent");
        for (const auto* map : {&color, &normal, &mix}) {
            if (!map->anisotropic_4x || map->lower_mips.size() + 1 != std::bit_width(std::max(map->width, map->height)) ||
                !valid_texture_mips(*map))
                throw std::runtime_error("Park paving lost an authored mip level");
        }
    }
    constexpr auto dirt = "PlazaA00";
    const auto other = GameAssetArchive(romfs, dirt).field_model(dirt, 1, {}, {}, 0, true);
    if (!other || std::ranges::any_of(other->scene.meshes, [](const Mesh& mesh) { return mesh.park_surface.has_value(); }))
        throw std::runtime_error("Park paving admission selected the alternate dirt plaza");
}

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

void check_furniture_emission(const std::filesystem::path& romfs) {
    struct Fixture {
        std::string_view model, remake;
        uint64_t albedo_fingerprint, normal_fingerprint;
        size_t meshes, vertices;
        float intensity, edge_sharpness;
        std::array<int, 3> normal;
        std::array<int, 4> tangent;
        std::array<uint32_t, 2> sample_position;
        std::array<uint8_t, 4> sample;
    };
    constexpr Fixture fixtures[]{
        {"FtrIllumiPresent", "FtrIllumiPresentReBody0", 0x78926e3255a360d3ull, 0xeadac779122056bdull,
         1, 344, 12, 1.5f, {206, 468, 9}, {64, -26, -107, -127}, {295, 91}, {74, 12, 16, 255}},
        {"FtrIllumiPresent", "FtrIllumiPresentReBody3", 0xe29658fab83c4a67ull, 0xf7ffa71d1f160647ull,
         1, 344, 12, 1.5f, {206, 468, 9}, {64, -26, -107, -127}, {49, 14}, {0, 32, 99, 255}},
        {"FtrStreetlamp", "FtrStreetlampReBody1", 0x2ec06a4dd7c9e31eull, 0x33ea84d0d59f63acull,
         3, 856, 14, 5.0f, {225, 244, -389}, {-114, 30, -47, 127}, {18, 84}, {57, 40, 24, 255}},
    };
    for (const auto& fixture : fixtures) {
        const native_scene::GameAssetArchive archive(romfs, fixture.model);
        const auto selected = std::string(fixture.remake);
        std::string_view witnessed;
        if (fixture.model == "FtrIllumiPresent")
            witnessed = fixture.remake.ends_with('0') ? "FtrIllumiPresentReBody3" : "FtrIllumiPresentReBody0";
        bool opened_match = false;
        const auto decoded = archive.furniture(fixture.model, 2, {witnessed, fixture.albedo_fingerprint}, {}, false,
            [&](std::string_view name) {
                opened_match |= name == fixture.remake;
                return native_scene::GameAssetArchive(romfs, name);
            });
        if (!opened_match || !decoded || decoded->variants[0] != fixture.remake || decoded->scene.meshes.size() != fixture.meshes)
            throw std::runtime_error("Could not select the original lamp remake " + selected);
        const auto& scene = decoded->scene;
        const auto& mesh = scene.meshes.front();
        const auto& emission = mesh.surface_emission;
        if (!emission || !emission->edge || emission->shape != 0 || !mesh.texture ||
            mesh.alpha_blend || mesh.alpha_cutoff || mesh.joint_count || mesh.positions.size() != fixture.vertices ||
            emission->texture >= scene.textures.size() || emission->edge->normal >= scene.textures.size() ||
            emission->texture == *mesh.texture || emission->edge->normal == *mesh.texture ||
            emission->texture == emission->edge->normal)
            throw std::runtime_error("Lamp emission changed the opaque base for " + selected);
        if (emission->intensity != fixture.intensity || emission->edge->sharpness != fixture.edge_sharpness ||
            emission->edge->intensity != 1.f || emission->fog_ignore ||
            emission->uv_transform != std::array{1.f, 1.f, 0.f, 0.f})
            throw std::runtime_error("Lamp emission lost the authored material constants for " + selected);
        const std::array normal{fixture.normal[0] / 511.f, fixture.normal[1] / 511.f, fixture.normal[2] / 511.f};
        const std::array tangent{fixture.tangent[0] / 127.f, fixture.tangent[1] / 127.f,
                                 fixture.tangent[2] / 127.f, fixture.tangent[3] / 127.f};
        if (mesh.surface_normals.size() != fixture.vertices || mesh.surface_tangents.size() != fixture.vertices ||
            mesh.surface_normals.front() != normal || mesh.surface_tangents.front() != tangent)
            throw std::runtime_error("Lamp emission lost the authored tangent basis for " + selected);

        const auto& color = scene.textures[emission->texture];
        const auto [x, y] = fixture.sample_position;
        if (!color.srgb || color.bc5_signed || color.width != 384 || color.height != 384 ||
            color.rgba.size() != native_scene::texture_payload_bytes(color) ||
            !std::ranges::equal(fixture.sample, std::span(color.rgba).subspan(4 * (size_t{y} * color.width + x), 4)))
            throw std::runtime_error("Lamp emission lost the original remake's RGB texels for " + selected);

        const auto& normal_map = scene.textures[emission->edge->normal];
        uint64_t normal_fingerprint = 14695981039346656037ull;
        for (const auto byte : normal_map.rgba) normal_fingerprint = (normal_fingerprint ^ byte) * 1099511628211ull;
        if (!normal_map.bc5_signed || normal_map.srgb || normal_map.width != 384 || normal_map.height != 384 ||
            normal_map.rgba.size() != native_scene::texture_payload_bytes(normal_map) ||
            normal_fingerprint != fixture.normal_fingerprint)
            throw std::runtime_error("Lamp emission lost the original signed normal blocks for " + selected);

        for (const auto& sibling : std::span(scene.meshes).subspan(1)) {
            const auto glass = sibling.soft_depth ? sibling.soft_depth->view_glass : std::nullopt;
            if (sibling.surface_emission ||
                (!glass && (!sibling.surface_normals.empty() || !sibling.surface_tangents.empty())) ||
                !sibling.texture || *sibling.texture >= scene.textures.size() ||
                *sibling.texture == emission->texture || *sibling.texture == emission->edge->normal)
                throw std::runtime_error("Lamp emission leaked into an unrelated surface for " + selected);
            if (glass && (!sibling.alpha_blend || glass->normal >= scene.textures.size() ||
                          glass->normal == emission->edge->normal || !scene.textures[glass->normal].bc5_signed ||
                          sibling.surface_normals.size() != sibling.positions.size() ||
                          sibling.surface_tangents.size() != sibling.positions.size()))
                throw std::runtime_error("Streetlamp glass lost its independent normal map for " + selected);
        }
        if (fixture.meshes > 1 && (std::ranges::count_if(scene.meshes, &native_scene::Mesh::alpha_blend) != 1 ||
            std::ranges::count_if(scene.meshes, [](const auto& part) {
                return part.soft_depth && part.soft_depth->view_glass;
            }) != 1))
            throw std::runtime_error("Streetlamp lost its separate glass pass for " + selected);
    }

    struct MaskFixture {
        std::string_view model, body, fabric;
        uint32_t bones, width;
        float intensity;
        std::array<float, 3> color;
    };
    constexpr MaskFixture masks[]{
        {"FtrCopy", "FtrCopyReBody0", "FtrCopyReFabric0", 7, 512, 5.f, {.06f, .7f, 1.f}},
        {"FtrCopy", "FtrCopyReBody1", "FtrCopyReFabric1", 7, 512, 5.f, {.06f, .7f, 1.f}},
        {"FtrMicrowave", "FtrMicrowaveReBody0", {}, 1, 256, 9.f, {1.f, .15f, 0.f}},
    };
    for (const auto& fixture : masks) {
        const native_scene::GameAssetArchive archive(romfs, fixture.model);
        const auto model = archive.furniture(fixture.model, fixture.bones, {fixture.body}, {fixture.fabric});
        if (!model || model->scene.meshes.size() != 2)
            throw std::runtime_error("Missing original masked furniture: " + std::string(fixture.model));
        const auto& scene = model->scene;
        const auto& emission = scene.meshes[0].surface_emission;
        if (!emission || emission->edge || scene.meshes[1].surface_emission || emission->shape != 0 ||
            emission->alpha_mask_color != fixture.color || emission->intensity != fixture.intensity)
            throw std::runtime_error("Incorrect authored furniture emission mask: " + std::string(fixture.model));
        const auto& mask = scene.textures.at(emission->texture);
        if (mask.srgb || !mask.bc7 || mask.width != fixture.width || mask.height != 256 ||
            mask.lower_mips.size() + 1 != std::bit_width(fixture.width) || !valid_texture_mips(mask))
            throw std::runtime_error("Furniture emission mask lost its linear BC7 mip chain");
    }

    struct CutoutFixture {
        std::string_view model, body, fabric;
        uint32_t bones, color_width, opacity_width;
        float intensity;
    };
    constexpr CutoutFixture cutouts[]{
        {"Ftr8fairMerrygoround", "Ftr8fairMerrygoroundReBody0", {}, 7, 384, 1024, 5.1f},
        {"Ftr8fairMerrygoround", "Ftr8fairMerrygoroundReBody3", {}, 7, 384, 1024, 5.1f},
        {"Ftr8fairFerriswheel", "Ftr8fairFerriswheelReBody3", {}, 7, 384, 512, 5.f},
        {"FtrDrinkmachine", "FtrDrinkmachineReBody0", "FtrDrinkmachineReFabric0", 2, 96, 128, 20.f},
    };
    for (const auto& fixture : cutouts) {
        const native_scene::GameAssetArchive archive(romfs, fixture.model);
        const auto fixture_scene = archive.furniture(fixture.model, fixture.bones, {fixture.body}, {fixture.fabric});
        if (!fixture_scene || fixture_scene->scene.meshes.size() < 2)
            throw std::runtime_error("Missing cutout furnishing mesh");
        const auto& scene = fixture_scene->scene;
        const auto& mesh = scene.meshes[1];
        const auto& emission = mesh.surface_emission;
        if (!emission || !emission->opacity || emission->shape != 1 || !mesh.texture || emission->edge ||
            !mesh.front_faces_only || mesh.alpha_cutoff != .5f || emission->intensity != fixture.intensity)
            throw std::runtime_error("Furniture emitter lost its independent cutout");
        const auto check_map = [&](uint32_t index, uint32_t width, bool srgb) {
            const auto& map = scene.textures.at(index);
            if (map.width != width || map.height != width || map.srgb != srgb || !map.anisotropic_4x ||
                map.lower_mips.size() + 1 != std::bit_width(width) || !valid_texture_mips(map))
                throw std::runtime_error("Cutout emitter lost authored sampling data");
        };
        check_map(*mesh.texture, fixture.color_width, true);
        check_map(emission->texture, fixture.color_width, true);
        check_map(*emission->opacity, fixture.opacity_width, false);
    }

    using native_scene::FurnishingUvMotion;
    struct FurnishingUvFixture {
        const char* model;
        const char* body;
        const char* fabric;
        uint32_t bones;
        size_t sections;
    };
    constexpr FurnishingUvFixture conveyors[]{
        {"FtrBeltconveyor", "FtrBeltconveyorReBody0", "", 1, 2},
        {"FtrBeltconveyor", "FtrBeltconveyorReBody5", "", 1, 2},
        {"FtrFactorydetector", "FtrFactorydetectorReBody0", "FtrFactorydetectorReFabric0", 4, 3},
        {"FtrFactorydetector", "FtrFactorydetectorReBody5", "FtrFactorydetectorReFabric4", 4, 3},
    };
    for (const auto& fixture : conveyors) {
        const native_scene::GameAssetArchive archive(romfs, fixture.model);
        const auto asset = archive.furniture(fixture.model, fixture.bones, {fixture.body}, {fixture.fabric}, true);
        if (!asset || asset->scene.meshes.size() != fixture.sections)
            throw std::runtime_error("Missing original conveyor sections");
        for (const auto& mesh : asset->scene.meshes) {
            const bool belt = mesh.furnishing_shape == 0;
            if (mesh.furnishing_uv != (belt ? FurnishingUvMotion::axis_aligned : FurnishingUvMotion::none))
                throw std::runtime_error("Conveyor UV state affected the wrong original section");
            if (!belt) continue;
            if (!mesh.texture || bool(mesh.joint_count) != (fixture.bones > 1))
                throw std::runtime_error("Conveyor belt lost its authored texture or skeletal binding");
            const auto& texture = asset->scene.textures.at(*mesh.texture);
            if (!texture.anisotropic_4x || texture.lower_mips.empty() || !valid_texture_mips(texture))
                throw std::runtime_error("Conveyor belt lost its authored repeating mip chain");
        }
    }
    const auto opacity_range = [](std::span<const uint8_t> rgba) {
        uint8_t lo = 255, hi = 0;
        for (size_t i = 0; i < rgba.size(); i += 4) {
            lo = std::min(lo, rgba[i]);
            hi = std::max(hi, rgba[i]);
        }
        return std::pair{lo, hi};
    };
    constexpr FurnishingUvFixture animated_cutouts[]{
        {"FtrChainsaw", "FtrChainsawReBody0", "", 3, 2},
        {"FtrChainsaw", "FtrChainsawReBody1", "", 3, 2},
        {"FtrBambooSomen", "", "", 1, 3},
    };
    for (const auto& fixture : animated_cutouts) {
        const native_scene::GameAssetArchive archive(romfs, fixture.model);
        const auto asset = archive.furniture(fixture.model, fixture.bones, {fixture.body}, {}, true);
        if (!asset || asset->scene.meshes.size() != fixture.sections)
            throw std::runtime_error(std::string("Missing original animated cutout sections: ") + fixture.model);
        const auto& meshes = asset->scene.meshes;
        const auto visible = std::ranges::find(meshes, 1u, &native_scene::Mesh::furnishing_shape);
        if (visible == meshes.end() || std::ranges::count(meshes, FurnishingUvMotion::axis_aligned,
                &native_scene::Mesh::furnishing_uv) != 1 ||
            visible->furnishing_uv != FurnishingUvMotion::axis_aligned || visible->alpha_cutoff != .5f ||
            !visible->texture || !visible->furnishing_opacity ||
            bool(visible->joint_count) != (fixture.bones > 1) || visible->alpha_blend)
            throw std::runtime_error("Animated furnishing lost its evaluated cutout binding");
        const auto& color = asset->scene.textures.at(*visible->texture);
        const auto& opacity = asset->scene.textures.at(*visible->furnishing_opacity);
        const bool chain = fixture.bones > 1;
        const auto [lo, hi] = opacity_range(opacity.rgba);
        const auto complete = [](const native_scene::Texture& texture) {
            return !texture.clamp && texture.anisotropic_4x && valid_texture_mips(texture) &&
                   texture.lower_mips.size() + 1 == std::bit_width(std::max(texture.width, texture.height));
        };
        if (!complete(color) || color.width != (chain ? 96 : 1536) || color.height != 96 ||
            !complete(opacity) || opacity.width != (chain ? 128 : 2048) || opacity.height != 128 ||
            hi < 128 || lo >= 128 || opacity_range(opacity.lower_mips.front()).first >= 128)
            throw std::runtime_error("Animated furnishing opacity lost its repeating mip chain");
    }
    for (const auto remake : {"FtrWashingmachineDrumReBody0", "FtrWashingmachineDrumReBody5"}) {
        const native_scene::GameAssetArchive archive(romfs, "FtrWashingmachineDrum");
        const auto asset = archive.furniture("FtrWashingmachineDrum", 2, {remake}, {}, true);
        if (!asset || asset->scene.meshes.size() != 3)
            throw std::runtime_error("Missing original drum washer");
        const auto& meshes = asset->scene.meshes;
        const auto& drum = meshes[0];
        if (!drum.texture || drum.joint_count == 0 || drum.furnishing_uv != FurnishingUvMotion::uniform_rotation ||
            meshes[1].furnishing_uv != FurnishingUvMotion::none || meshes[2].furnishing_uv != FurnishingUvMotion::none ||
            drum.surface_emission || meshes[1].surface_emission || !meshes[2].surface_emission ||
            meshes[2].surface_emission->shape != 2)
            throw std::runtime_error("Washer motion affected a different material");
        const auto& texture = asset->scene.textures.at(*drum.texture);
        if (texture.width != 192 || texture.height != 192 || texture.lower_mips.size() != 7 ||
            !texture.anisotropic_4x || !valid_texture_mips(texture))
            throw std::runtime_error("Washer drum lost its authored repeating mip chain");
    }
    const native_scene::GameAssetArchive intercom(romfs, "FtrIntercom");
    const auto monitor = intercom.furniture("FtrIntercom", 1, {}, {});
    if (!monitor || monitor->scene.meshes.size() != 2 || monitor->scene.meshes[0].surface_emission ||
        !monitor->scene.meshes[1].surface_emission || monitor->scene.meshes[1].surface_emission->intensity != 0.f)
        throw std::runtime_error("Intercom lost the authored unlit display state");
}

void check_festive_bulb_emission(const std::filesystem::path& romfs) {
    struct Fixture {
        std::string_view model, variant, bulb_shape;
        size_t meshes;
        std::array<uint8_t, 4> texel;
    };
    constexpr Fixture fixtures[]{
        {"FtrTreeXmasLEvent", {}, "BlueLight01__mLight", 3, {198, 154, 24, 255}},
        {"FtrTreeXmasL", "FtrTreeXmasLReBody0", "BlueLight00__mLight", 3, {198, 154, 33, 255}},
        {"FtrTreeXmasS", "FtrTreeXmasSReBody0", "pSphere16__mLight", 2, {198, 154, 33, 255}},
    };
    for (const auto& fixture : fixtures) {
        const auto name = std::string(fixture.model);
        const native_scene::GameAssetArchive archive(romfs, fixture.model);
        const auto decoded = archive.furniture(fixture.model, 1, {fixture.variant}, {});
        if (!decoded || decoded->scene.meshes.size() != fixture.meshes || decoded->variants[0] != fixture.variant)
            throw std::runtime_error("Missing base or remake furniture surfaces for " + name);
        const auto& meshes = decoded->scene.meshes;
        const auto& bulbs = meshes[1];
        const auto geometry = archive.mesh(fixture.model, fixture.bulb_shape, true);
        if (bulbs.positions != geometry.positions || bulbs.texcoords != geometry.texcoords || !bulbs.texture ||
            bulbs.alpha_cutoff || bulbs.alpha_blend ||
            std::ranges::count_if(meshes, [](const auto& mesh) { return mesh.surface_emission.has_value(); }) != 1)
            throw std::runtime_error("Festive bulb emission changed the opaque geometry or leaked into the branches for " + name);
        const auto& glow = bulbs.surface_emission;
        if (!glow || glow->shape != 1 || glow->intensity != 1.f || glow->edge || glow->fog_ignore ||
            glow->texture == *bulbs.texture || glow->uv_transform != std::array{1.f, 1.f, 0.f, 0.f})
            throw std::runtime_error("Missing authored RGB emission and intensity for " + name);
        const auto& image = decoded->scene.textures.at(glow->texture);
        constexpr std::array<uint8_t, 4> unlit{0, 0, 0, 255};
        if (!image.srgb || image.width != 96 || image.height != 96 ||
            image.rgba.size() != native_scene::texture_payload_bytes(image) ||
            !std::ranges::equal(fixture.texel, std::span(image.rgba).first<4>()) ||
            !std::ranges::equal(unlit, std::span(image.rgba).subspan<48 * 4, 4>()))
            throw std::runtime_error("Festive bulb emission lost the original lit and unlit texels for " + name);
    }
}

void check_bulletin_board_surfaces(const std::filesystem::path& romfs) {
    struct Fixture { const char* model; const char* shape; const char* texture; };
    constexpr Fixture boards[]{
        {"EvtobjBbs", "back_low__mBbs", "mBbs_Alb"},
        {"EvtobjBbsWood", "EvtobjBbsWood_pCube805__mBbsWood", "mBbsWood_Alb"},
    };
    native_scene::GameWorldAssets world(romfs);
    native_scene::GameWorldAssets park_world(romfs, true);
    for (const auto& board : boards) {
        const native_scene::WorldMeshRecipe recipe{
            .archive = board.model, .model = board.model, .shape = board.shape,
            .material = {.color = native_scene::WorldTextureSource{board.model, board.texture}},
        };
        const auto streamed = world.decode(recipe);
        const native_scene::GameAssetArchive asset(romfs, board.model);
        const auto placed = asset.field_model(board.model, 1, {}, {}, 1);
        if (!placed || streamed.meshes.size() != 1 || placed->scene.meshes.size() != 1)
            throw std::runtime_error(std::string("Missing the authored bulletin board surface for ") + board.model);
        const auto& base = streamed.meshes.front();
        const auto& field = placed->scene.meshes.front();
        if (!base.rigid_wave || !field.rigid_wave || !base.texture || !field.texture || base.alpha_cutoff ||
            field.alpha_cutoff || base.alpha_blend || field.alpha_blend || base.positions != field.positions ||
            base.indices != field.indices || base.texcoords != field.texcoords ||
            streamed.textures.at(*base.texture).rgba != placed->scene.textures.at(*field.texture).rgba)
            throw std::runtime_error(std::string("Bulletin board lost its original opaque geometry or paper ordering for ") + board.model);

        const auto park_placed = asset.field_model(board.model, 1, {}, {}, 1, true);
        if (!park_placed || park_placed->scene.meshes.size() != 1)
            throw std::runtime_error(std::string("Missing the Park field board for ") + board.model);
        const auto park_streamed = park_world.decode(recipe);
        const auto check_material = [&](const native_scene::Scene& scene) {
            const auto& mesh = scene.meshes.at(0);
            if (scene.meshes.size() != 1 || !mesh.park_surface || !mesh.texture || !mesh.rigid_wave ||
                mesh.positions != base.positions || mesh.indices != base.indices || mesh.texcoords != base.texcoords ||
                mesh.surface_normals.size() != mesh.positions.size() || mesh.surface_tangents.size() != mesh.positions.size())
                throw std::runtime_error(std::string("Park changed the authored board geometry for ") + board.model);
            const auto& material = *mesh.park_surface;
            const auto& albedo = scene.textures.at(material.albedo);
            const auto& normal = scene.textures.at(material.normal);
            const auto& mix = scene.textures.at(material.mix);
            if (material.roughness_channel != 2 || material.dielectric_f0 != .04f || material.ambient != 1.5f ||
                !albedo.bc1 || !albedo.srgb || albedo.lower_mips.size() != 9 ||
                !normal.bc5_signed || normal.lower_mips.size() != 9 || !mix.bc1 || mix.srgb || mix.lower_mips.size() != 8)
                throw std::runtime_error(std::string("Park lost the original board texture chains for ") + board.model);
        };
        check_material(park_streamed);
        check_material(park_placed->scene);
    }
}

void check_aquarium(const std::filesystem::path& romfs) {
    struct Fixture {
        const char* model;
        uint32_t joints, meshes, blended;
        float fog_start;
        uint8_t fog_alpha;
    };
    constexpr Fixture fixtures[]{
        {"FtrFishKoi", 6, 5, 2, 0.8f, 117},
        {"FtrFishKingyo", 5, 4, 1, 0.f, 255},
    };
    for (const auto& fixture : fixtures) {
        const native_scene::GameAssetArchive archive(romfs, fixture.model);
        const auto asset = archive.furniture(fixture.model, fixture.joints, {}, {});
        if (!asset || asset->scene.meshes.size() != fixture.meshes || asset->attachment != -1 || asset->bindings.empty())
            throw std::runtime_error(std::string("Missing aquarium geometry or evaluated-joint bindings for ") + fixture.model);
        const auto& meshes = asset->scene.meshes;
        if (!meshes.front().alpha_cutoff || !meshes.front().front_faces_only || meshes.front().skin.empty() ||
            std::ranges::count_if(meshes, &native_scene::Mesh::alpha_blend) != fixture.blended ||
            !std::ranges::all_of(meshes, [&](const auto& mesh) {
                return !mesh.skin.empty() && mesh.joint_count == asset->bindings.size();
            }))
            throw std::runtime_error(std::string("Missing aquarium fish cutout, transparent sections or rigid tank joint for ") + fixture.model);
        const auto water = std::ranges::find_if(meshes, [](const auto& mesh) {
            return mesh.soft_depth && mesh.soft_depth->square_depth_fade;
        });
        if (water == meshes.end() || !water->texture || !water->alpha_blend ||
            !water->soft_depth->unlit_pigment || water->soft_depth->fade_start != fixture.fog_start ||
            water->soft_depth->fade_range != 10.f - fixture.fog_start ||
            asset->scene.textures.at(*water->texture).rgba != std::vector<uint8_t>{128, 128, 128, fixture.fog_alpha})
            throw std::runtime_error(std::string("Aquarium water lost its authored fog recipe for ") + fixture.model);
        const auto glass = std::ranges::find_if(meshes, [](const auto& mesh) {
            return mesh.soft_depth && mesh.soft_depth->fresnel_alpha_bias;
        });
        if (fixture.blended == 2 && (glass == meshes.end() || *glass->soft_depth->fresnel_alpha_bias != 0.1f))
            throw std::runtime_error(std::string("Aquarium glass lost its authored Fresnel alpha for ") + fixture.model);
        const auto rear = std::ranges::find_if(meshes, [](const auto& mesh) { return mesh.aquarium_back_reflectance > 0.f; });
        if (fixture.blended == 2 && (rear == meshes.end() || rear->aquarium_back_reflectance != 77.f / 255.f))
            throw std::runtime_error(std::string("Aquarium rear glass lost its authored mix map for ") + fixture.model);
    }
}

void check_insect_cages(const std::filesystem::path& romfs) {
    struct Fixture { const char* model; uint32_t bones; size_t specimen_indices, enclosure_indices; bool green; };
    constexpr Fixture fixtures[]{
        {"FtrInsectKabutomushi", 5, 2520, 501, false},
        {"FtrInsectAgehacho", 6, 2190, 786, true},
    };
    for (const auto& fixture : fixtures) {
        const native_scene::GameAssetArchive archive(romfs, fixture.model);
        const auto asset = archive.furniture(fixture.model, fixture.bones, {}, {});
        const auto name = std::string(fixture.model);
        if (!asset || asset->scene.meshes.size() != 4 || asset->attachment != -1 || asset->bindings.empty())
            throw std::runtime_error("Missing live specimen or enclosure geometry for " + name);
        const auto& meshes = asset->scene.meshes;
        const auto& specimen = meshes[0];
        const auto& cage = meshes[1];
        const auto& inner = meshes[2];
        const auto& outer = meshes[3];
        if (specimen.indices.size() != fixture.specimen_indices || !specimen.alpha_cutoff || specimen.skin.empty() ||
            cage.indices.size() != fixture.enclosure_indices || cage.alpha_cutoff || cage.skin.empty() || !cage.texture)
            throw std::runtime_error("Missing specimen cutout or opaque enclosure for " + name);
        const auto& body = asset->scene.textures.at(*cage.texture);
        if (body.width != 512 || body.height != 512)
            throw std::runtime_error("Missing authored enclosure material mask for " + name);
        const auto lid = std::span(body.rgba).subspan(4 * (512 * 48 + 45), 4);
        if (lid[3] != 255 || (fixture.green ? lid[0] != 0 || lid[1] <= 100 || lid[2] != 0 : lid[0] >= 64))
            throw std::runtime_error("Missing authored lid color for " + name);
        if (inner.indices.size() != 90 || !inner.front_faces_only || inner.alpha_blend || inner.skin.empty() ||
            !outer.alpha_blend || !outer.soft_depth || outer.indices.size() != 426 || outer.skin.empty() ||
            outer.soft_depth->fresnel_alpha_bias != 0.1f || !outer.texture)
            throw std::runtime_error("Missing authored glass sides and grazing opacity for " + name);
        const auto& glass = asset->scene.textures.at(*outer.texture);
        if (!std::ranges::equal(std::array<uint8_t, 4>{188, 188, 188, 1}, std::span(glass.rgba).first<4>()))
            throw std::runtime_error("Missing neutral glass tint or authored opacity mask for " + name);
    }
}

void check_furnishing_admission(const std::filesystem::path& romfs) {
    using namespace native_scene;
    struct Fixture {
        const char* model;
        uint32_t bones;
        std::string_view remake;
        size_t indices;
        uint32_t grade_width, grade_height, mix_width, normal_width;
        float emission_scale, emission_exponent;
        int shadow_casters;
    };
    constexpr Fixture fixtures[]{
        {"FtrIceCounter", 1, {}, 2952, 128, 9, 512, 768, .82f, 3.04f, 2},
        {"FtrPsychicset", 2, "FtrPsychicsetReBody0", 1212, 64, 64, 64, 48, .56f, 1.8f, 3},
    };
    const auto is_glass = [](const Mesh& mesh) { return mesh.soft_depth && mesh.soft_depth->view_glass; };
    for (const auto& fixture : fixtures) {
        const GameAssetArchive archive(romfs, fixture.model);
        const auto result = archive.furniture(fixture.model, fixture.bones, {fixture.remake}, {}, true);
        const std::string name = fixture.model;
        if (!result) throw std::runtime_error("Missing gradation furniture " + name);
        const auto& scene = result->scene;
        if (std::ranges::count_if(scene.meshes, &Mesh::casts_directional_shadow) != fixture.shadow_casters)
            throw std::runtime_error("Missing authored directional caster selection for " + name);
        const auto mesh = std::ranges::find_if(scene.meshes, [](const Mesh& part) { return part.furnishing_gradient.has_value(); });
        if (mesh == scene.meshes.end() || mesh->indices.size() != fixture.indices || mesh->alpha_blend ||
            !mesh->texture || mesh->surface_normals.size() != mesh->positions.size() ||
            mesh->surface_tangents.size() != mesh->positions.size() || std::ranges::count_if(scene.meshes, is_glass) != 1)
            throw std::runtime_error("Missing authored opaque gradation or adjacent glass for " + name);
        const auto& gradient = *mesh->furnishing_gradient;
        const auto& grade = scene.textures.at(*mesh->texture);
        const auto& mix = scene.textures.at(gradient.mix);
        const auto& normal = scene.textures.at(gradient.normal);
        if (!grade.srgb || !grade.clamp || grade.width != fixture.grade_width || grade.height != fixture.grade_height ||
            !mix.bc1 || mix.srgb || mix.clamp || mix.width != fixture.mix_width || mix.lower_mips.empty() ||
            !normal.bc5_signed || normal.clamp || normal.width != fixture.normal_width || normal.lower_mips.empty() ||
            gradient.indirect_scale != std::array{-.7f, -.7f} || gradient.row != 0.f || gradient.mix_blue_scale != 1.2f ||
            gradient.emission_u_scale != fixture.emission_scale || gradient.emission_exponent != fixture.emission_exponent ||
            gradient.diffuse_probe_gain != .1f || gradient.emission_intensity != 1.8f)
            throw std::runtime_error("Missing authored gradation textures or controls for " + name);
    }

    const GameAssetArchive gold_archive(romfs, "FtrSplatoonGoldikura");
    const auto gold = gold_archive.furniture("FtrSplatoonGoldikura", 7, {}, {}, true);
    if (!gold || std::ranges::count_if(gold->scene.meshes, is_glass) != 1)
        throw std::runtime_error("Gold-ikura did not assemble its separate glass");
    std::vector<const Mesh*> cutouts;
    for (const auto& mesh : gold->scene.meshes)
        if (mesh.alpha_cutoff == .5f && !mesh.alpha_blend && !mesh.front_faces_only && mesh.texture) cutouts.push_back(&mesh);
    if (cutouts.size() != 2 || cutouts[0]->texture != cutouts[1]->texture)
        throw std::runtime_error("Gold-ikura lost its shared, two-sided albedo cutout");
    const auto& albedo = gold->scene.textures.at(*cutouts[0]->texture);
    if (albedo.width != 384 || albedo.height != 384 || albedo.lower_mips.size() != 8 || !albedo.anisotropic_4x)
        throw std::runtime_error("Gold-ikura lost its authored albedo mip chain");
    // The original BC1 base level selects only solid alpha, even though the shapes use the mask program.
    for (size_t alpha = 3; alpha < albedo.rgba.size(); alpha += 4)
        if (albedo.rgba[alpha] != 255) throw std::runtime_error("Gold-ikura changed the original base opacity");
}

void check_directional_caster_assets(const std::filesystem::path& romfs) {
    using native_scene::GameAssetArchive;
    using native_scene::GameWorldAssets;
    using native_scene::WorldMeshRecipe;
    const GameAssetArchive road(romfs, "FldUnitRoadBrick");
    const GameAssetArchive cliff(romfs, "FldUnitCliff");
    const GameAssetArchive oak(romfs, "PltTreeOak");
    if (road.mesh("RoadBrick0A_0", "Road__mRoadBrick", false).casts_directional_shadow ||
        !cliff.mesh("Cliff0A_0", "Cliff__mCliff", false).casts_directional_shadow ||
        cliff.mesh("Cliff0A_0", "PGrassBA__mProcGrass", false).casts_directional_shadow ||
        !oak.mesh("PltTreeOak4", "TrunkBottom__mPltTreeOakTrunk", false).casts_directional_shadow)
        throw std::runtime_error("Directional caster selection lost terrain flags or the tree proxy fallback");

    struct Tree {
        const char* archive;
        const char* model;
        const char* trunk;
        size_t shadow_sections;
    };
    constexpr Tree trees[]{
        {"PltTreeOak", "PltTreeOak3", "TrunkBottom__mPltTreeOakTrunk", 3},
        {"PltTreeOak", "PltTreeOak4", "TrunkBottom__mPltTreeOakTrunk", 2},
        {"PltTreeOakSakura", "PltTreeOak3Sakura", "TrunkBottom__mTreeOakSakuraTrunk", 2},
        {"PltTreeOakSakura", "PltTreeOak4Sakura", "TrunkBottom__mTreeOakTrunkSakura", 2},
        {"PltTreeOakSnow", "PltTreeOak3Snow", "TrunkBottom__mPltTreeOakWinterTrunk", 2},
        {"PltTreeOakSnow", "PltTreeOak4Snow", "TrunkBottom__mPltTreeOakWinterTrunk", 2},
        {"PltTreeOak", "PltTreeOak4Stump", "TrunkBottom__mPltTreeOakTrunk", 0},
    };
    GameWorldAssets world(romfs);
    for (const auto& tree : trees) {
        const WorldMeshRecipe recipe{.archive = tree.archive, .model = tree.model, .shape = tree.trunk, .foreground = true};
        const auto proxies = world.decode_shadow_companions(recipe);
        if (proxies.meshes.size() != tree.shadow_sections || !proxies.textures.empty() ||
            !std::ranges::all_of(proxies.meshes, [](const native_scene::Mesh& mesh) {
                return mesh.casts_directional_shadow && mesh.directional_shadow_only && !mesh.directional_shadow_fallback &&
                       mesh.rigid_wave && !mesh.joint_count && !mesh.texture && !mesh.alpha_cutoff;
            })) throw std::runtime_error(std::string("Incorrect original tree shadow companions for ") + tree.model);
    }
    const auto mature = world.decode_shadow_companions(
        {.archive = "PltTreeOak", .model = "PltTreeOak4", .shape = "TrunkBottom__mPltTreeOakTrunk", .foreground = true});
    const std::array shapes{"L02_011_1__mShadowShake", "LB014_1__mShadow"};
    for (size_t i = 0; i < shapes.size(); ++i) {
        const auto raw = oak.mesh("PltTreeOak4", shapes[i], false);
        if (mature.meshes[i].positions != raw.positions || mature.meshes[i].indices != raw.indices)
            throw std::runtime_error("Native oak companion changed the original shadow geometry");
    }
}

void check_foliage_shadow_masks(const std::filesystem::path& romfs) {
    using namespace native_scene;
    struct Fixture {
        const char* archive;
        const char* model;
        const char* shape;
        const char* gray;
        const char* gradient;
        const char* opacity;
        std::array<size_t, 4> covered_texels;
    };
    constexpr Fixture fixtures[]{
        {"PltTreeCedar", "PltTreeCedar4", "DDLeafS_L13_1__mPltTreeCedarLeaf",
         "mPltTreeCedarLeaf_AlbGry", "mPltTreeCedarLeafColor_Grd", "mPltTreeCedarLeaf_OP", {49675, 12392, 3170, 787}},
        {"PltTreePalm", "PltTreePalm4", "pCylinder12_1__mPltTreePalmLeaf",
         "mPltTreePalmLeaf_AlbGry", "mPltTreePalmLeafColor_Grd", "mPltTreePalmLeaf_OP", {38678, 9662, 2414, 610}},
        {"PltTreePalm", "PltTreePalm4", "pCylinder22__mPltTreePalmTrunk",
         "mPltTreePalmTrunk_AlbGry", "mPltTreePalmTrunkColor_Grd", "mPltTreePalmTrunk_OP", {59918, 15026, 3745, 930}},
        {"PltTreeBamboo", "PltTreeBamboo4", "Bamboo_LeafMa_10__mPltTreeBambooLeaf",
         "mPltTreeBambooLeaf_AlbGry", "mPltTreeBambooLeafColor_Grd", "mPltTreeBambooLeaf_OP", {31383, 7862, 1975, 483}},
    };
    GameWorldAssets world(romfs);
    for (const auto& fixture : fixtures) {
        const WorldMeshRecipe recipe{
            .archive = fixture.archive, .model = fixture.model, .shape = fixture.shape,
            .material = {.color = WorldTextureSource{fixture.archive, fixture.gray},
                         .opacity = WorldTextureSource{fixture.archive, fixture.opacity},
                         .gradient = WorldTextureSource{fixture.archive, fixture.gradient}},
            .cutoff = .5f,
        };
        const auto scene = world.decode(recipe);
        const auto& mesh = scene.meshes.at(0);
        if (!mesh.foliage || !mesh.foliage->authored_shadow_mips || !mesh.foliage->opacity ||
            !valid_foliage_textures(*mesh.foliage, scene.textures))
            throw std::runtime_error(std::string("Missing authored foliage depth opacity: ") + fixture.opacity);
        const auto& texture = scene.textures.at(*mesh.foliage->opacity);
        if (texture.lower_mips.size() != 8 ||
            !scene.textures.at(mesh.foliage->gray).lower_mips.empty() ||
            !scene.textures.at(mesh.foliage->gradient).lower_mips.empty())
            throw std::runtime_error(std::string("Foliage sampling changed the original color paths: ") + fixture.opacity);
        for (size_t level = 0; level < fixture.covered_texels.size(); ++level) {
            const auto& pixels = level == 0 ? texture.rgba : texture.lower_mips[level - 1];
            size_t covered = 0;
            for (size_t pixel = 0; pixel < pixels.size(); pixel += 4)
                covered += pixels[pixel] >= 128;
            if (covered != fixture.covered_texels[level])
                throw std::runtime_error(std::string("Foliage shadow mip lost original coverage: ") + fixture.opacity);
        }
    }
    const auto& cedar = fixtures[0];
    const auto unverified = world.decode({
        .archive = cedar.archive, .model = cedar.model, .shape = cedar.shape,
        .material = {.color = WorldTextureSource{cedar.archive, cedar.gray},
                     .opacity = WorldTextureSource{cedar.archive, cedar.gray},
                     .gradient = WorldTextureSource{cedar.archive, cedar.gradient}},
        .cutoff = .5f,
    });
    const auto& foliage = *unverified.meshes.at(0).foliage;
    const auto& opacity = unverified.textures.at(*foliage.opacity);
    if (foliage.authored_shadow_mips || opacity.anisotropic_4x || !opacity.lower_mips.empty())
        throw std::runtime_error("Unverified foliage opacity changed its legacy sampling");
}

void check_room_finish_sampling(const std::filesystem::path& romfs) {
    using namespace native_scene;
    struct Finish {
        const char* model;
        const char* archive;
        uint32_t section, width, height;
        size_t mip_count;
        bool clamp_v;
        std::array<uint8_t, 8> final_block;
    };
    constexpr Finish fixtures[]{
        {"RoomMdlFloor6x6", "RoomTexFloorCommon00", 0, 1024, 1024, 10, false, {0xc3, 0x51, 0xc3, 0x51}},
        {"RoomMdlFloor10x10", "RoomTexFloorCommon00", 2, 1024, 1024, 10, false, {0xc3, 0x51, 0xc3, 0x51}},
        {"RoomMdlWall", "RoomTexWallCountry03", 0, 256, 512, 9, true, {0x4c, 0x8c, 0x4c, 0x8c}},
    };
    for (const auto& fixture : fixtures) {
        const GameAssetArchive shell(romfs, fixture.model);
        const auto model = shell.room_surface(fixture.model, 1, fixture.section, fixture.archive, true);
        if (!model || model->scene.meshes.size() != 1 || model->scene.textures.size() != 4 ||
            model->scene.meshes.front().texture != 0)
            throw std::runtime_error("Missing authored room finish " + std::string(fixture.archive));
        const auto& mesh = model->scene.meshes.front();
        const auto& textures = model->scene.textures;
        const auto& color = textures.front();
        if (color.srgb ||
            color.width != fixture.width || color.height != fixture.height ||
            color.lower_mips.size() != fixture.mip_count || !valid_texture_mips(color) ||
            !color.anisotropic_4x || color.clamp_v != fixture.clamp_v || color.clamp || color.repeat_v)
            throw std::runtime_error("Room finish lost authored sampling for " + std::string(fixture.archive));
        const auto fallback_only = shell.room_surface(fixture.model, 1, fixture.section, fixture.archive);
        if (!fallback_only || fallback_only->scene.meshes.size() != 1 || fallback_only->scene.textures.size() != 1 ||
            fallback_only->scene.meshes.front().park_surface ||
            fallback_only->scene.textures.front().rgba != color.rgba ||
            fallback_only->scene.textures.front().lower_mips != color.lower_mips)
            throw std::runtime_error("Disabled room lighting changed the display finish");
        std::array<uint8_t, 4> final_texel{};
        nx::nvn::bc_decode(0x42, fixture.final_block.data(), 1, 1, 1, final_texel.data());
        if (!std::ranges::equal(color.lower_mips.back(), final_texel))
            throw std::runtime_error("Room finish changed the original smallest mip for " + std::string(fixture.archive));

        if (!mesh.park_surface || mesh.park_surface->indoor_roughness_scale != .5f ||
            mesh.park_surface->dielectric_f0 != .04f || mesh.park_surface->ambient != 1.5f ||
            mesh.park_surface->roughness_channel != 2 || mesh.park_surface->albedo != 1 ||
            mesh.park_surface->normal != 2 || mesh.park_surface->mix != 3 ||
            mesh.surface_normals.size() != mesh.positions.size() || mesh.surface_tangents.size() != mesh.positions.size())
            throw std::runtime_error("Room finish lost its authored Park inputs for " + std::string(fixture.model));
        if (!textures[1].srgb || !matches_park_color(textures[1], color) || !textures[2].bc5_signed ||
            textures[2].srgb || !textures[3].bc1 || textures[3].srgb)
            throw std::runtime_error("Room finish lost its original map encodings for " + std::string(fixture.archive));
        for (const auto& map : std::span(textures).subspan(1)) {
            if (map.width != fixture.width || map.height != fixture.height || map.lower_mips.size() != fixture.mip_count ||
                !valid_texture_mips(map) || !map.anisotropic_4x || map.clamp_v != fixture.clamp_v || map.clamp || map.repeat_v)
                throw std::runtime_error("Room material maps lost their original sampling for " + std::string(fixture.model));
        }
    }

    constexpr std::string_view curtain = "RoomMdlCurtainNml";
    const auto fallback = GameAssetArchive(romfs, curtain).room_surface(curtain, 10, 0, "RoomTexCurtainNmlCheck02", true);
    if (!fallback || fallback->scene.meshes.size() != 1 || fallback->scene.textures.size() != 1 ||
        fallback->scene.meshes.front().texture != 0 || fallback->scene.meshes.front().park_surface)
        throw std::runtime_error("Room material admission changed the curtain fallback");
}

void check_room_probe_black_vr(const std::filesystem::path& romfs) {
    using namespace native_scene;
    const GameAssetArchive background(romfs, "BlackVR");
    const auto source = background.room_probe_black_vr();
    const auto original = background.mesh("black_vr", "SkyDaytime__VR_SkyDaytime00", false);
    if (!source || !valid_room_probe_source(*source) || source->indices.size() != 2160 ||
        source->indices != original.indices || source->positions != original.positions ||
        source->color != std::array{0.f, 0.f, 0.f, 1.f})
        throw std::runtime_error("Room probe changed the verified original BlackVR shape or radiance");
    if (GameAssetArchive(romfs, "RoomMdlFloor6x6").room_probe_black_vr())
        throw std::runtime_error("BlackVR admitted an unrelated room model");
}

void check_home_room_probe_surfaces(const std::filesystem::path& romfs) {
    using namespace native_scene;
    using Ao = HomeRoomProbeFloorAo;
    struct Fixture {
        const char* model;
        const char* finish;
        uint32_t shape, indices;
        bool floor;
        std::array<uint16_t, 2> size{6, 6};
        Ao floor_ao{};
    };
    constexpr Fixture fixtures[]{
        {"RoomMdlFloor6x6", "RoomTexFloorCommon00", 0, 6, true},
        {"RoomMdlFloor4x4", "RoomTexFloorCommon00", 0, 6, true, {4, 4}, Ao::floor_8x8},
        {"RoomMdlFloor6x8", "RoomTexFloorCommon00", 1, 6, true, {6, 8}, Ao::floor_8x8},
        {"RoomMdlFloor8x8", "RoomTexFloorCommon00", 1, 6, true, {8, 8}, Ao::floor_8x8},
        {"RoomMdlWall", "RoomTexWallCountry03", 0, 6, false},
        {"RoomMdlWindowWallSquare2m", "RoomTexWallCountry03", 1, 24, false},
        {"RoomMdlEntranceNml2m", "RoomTexWallCountry03", 4, 42, false},
        {"RoomMdlWall", "RoomTexWallCountry00", 0, 6, false},
        {"RoomMdlWall", "RoomTexWallCountry03", 0, 6, false, {6, 8}},
    };
    const GameAssetArchive shared(romfs, "RoomTexShareTexture");
    const auto check_blocks = [](const HomeRoomProbeBlockMap& map, uint32_t width, uint32_t height, bool clamp_v,
                                 std::array<uint8_t, 8> base_block, std::array<uint8_t, 8> last_block) {
        if (map.width != width || map.height != height || map.clamp_v != clamp_v ||
            map.mips.size() != std::bit_width(std::max(width, height)))
            throw std::runtime_error("Home probe lost an authored BC4 texture or its sampler");
        for (const auto& mip : map.mips) {
            if (mip.size() != uint64_t{(width + 3) / 4} * ((height + 3) / 4) * 8)
                throw std::runtime_error("Home probe lost original BC4 blocks in a mip");
            width = std::max(1u, width / 2);
            height = std::max(1u, height / 2);
        }
        if (!std::ranges::equal(std::span(map.mips.front()).first(8), base_block) ||
            !std::ranges::equal(map.mips.back(), last_block))
            throw std::runtime_error("Home probe read the wrong BC4 texture from the original archive");
    };
    for (const auto& fixture : fixtures) {
        const GameAssetArchive shell(romfs, fixture.model), finish(romfs, fixture.finish);
        const HomeRoomProbeSurfaceKey key{fixture.model, fixture.finish, fixture.shape, fixture.size, fixture.floor_ao};
        const auto probe = shell.home_room_probe_surface(key, finish, shared);
        const auto color = shell.room_surface(fixture.model, 1, fixture.shape, fixture.finish, true);
        if (!probe || !color || color->scene.textures.size() != 4 || color->scene.meshes.size() != 1)
            throw std::runtime_error("Missing verified home probe section for " + key.model);
        const auto& mesh = probe->mesh;
        const auto& draw = color->scene.meshes.front();
        if (!mesh.park_surface || mesh.texture != 0 || mesh.park_surface->albedo != 0 || mesh.park_surface->normal != 1 ||
            mesh.park_surface->mix != 2 || !mesh.front_faces_only || mesh.indices.size() != fixture.indices ||
            mesh.positions != draw.positions || mesh.indices != draw.indices || mesh.texcoords != draw.texcoords ||
            mesh.surface_normals != draw.surface_normals || mesh.surface_tangents != draw.surface_tangents ||
            !std::ranges::equal(probe->maps, std::span(color->scene.textures).subspan(1)))
            throw std::runtime_error("Home probe changed original geometry or shared finish maps for " + key.model);
        if (probe->material.inside_ao_multiply_intensity != (fixture.floor ? 1.f : .5f) ||
            probe->material.ibl_const_albedo_brightness != .22f || probe->material.material_indirect_scale != .3f ||
            probe->material.const_float0 != (fixture.floor ? .5f : 0.f) || probe->material.const_float1 != 0.f ||
            probe->material.indirect_scale != (fixture.floor ? std::array{1.f, 1.f} : std::array{.05f, .04f}) ||
            probe->material.const_color0 != (fixture.floor ? std::array{.7f, .5f, 1.f, 1.f} : std::array{1.f, 1.f, 1.f, 1.f}) ||
            probe->material.const_color1 != (fixture.floor ? std::array{245.f / 255.f, 245.f / 255.f, 245.f / 255.f, 1.f} :
                                                            std::array{1.f, 1.f, 1.f, 1.f}) ||
            axis_aligned_texture_transform(probe->material.tex_srt2) != std::array{1.f, 1.f, 0.f, 0.f} ||
            probe->floor_gradation.has_value() != fixture.floor || probe->wall_height.has_value() == fixture.floor)
            throw std::runtime_error("Home probe lost the original floor or wall material for " + key.model);
        if (fixture.floor) {
            if (fixture.floor_ao == Ao::floor_8x8)
                check_blocks(probe->occlusion, 1024, 1024, false, {0x35, 0x33, 0x00, 0x09, 0x80}, {0xd6, 0xd6});
            else
                check_blocks(probe->occlusion, 768, 768, false, {0x28, 0x26, 0x05}, {0xdb, 0xdb});
            check_blocks(*probe->floor_gradation, 512, 512, false, {0xff, 0, 0x49, 0x92, 0x24, 0x49, 0x92, 0x24}, {0x33, 0x33});
        } else {
            check_blocks(probe->occlusion, 2048, 1024, true, {0x0a, 0x06, 0xb6, 0xdd, 0xb6, 0xdb, 0x06}, {0xbd, 0xbd});
            constexpr std::array<uint8_t, 8> height_block{0xff, 0, 0x49, 0x92, 0x24, 0x49, 0x92, 0x24};
            check_blocks(*probe->wall_height, 256, 512, true, height_block, height_block);
        }
    }

    const GameAssetArchive wall(romfs, "RoomMdlWall"), finish(romfs, "RoomTexWallCountry03");
    if (wall.home_room_probe_surface({"RoomMdlWall", "RoomTexWallCountry03", 0, {5, 8}}, finish, shared) ||
        wall.home_room_probe_surface({"RoomMdlWall", "RoomTexWallCountry03", 0, {6, 6}, Ao::floor_8x8}, finish, shared) ||
        wall.home_room_probe_surface({"RoomMdlWall", "RoomTexWallCountry00", 0, {6, 6}}, finish, shared) ||
        wall.home_room_probe_surface({"RoomMdlWall", "RoomTexWallCountry03", 1, {6, 6}}, finish, shared) ||
        wall.home_room_probe_surface({"RoomMdlWall", "RoomTexWallCountry03", 0, {6, 6}}, finish, wall))
        throw std::runtime_error("Home probe accepted an unwitnessed layout, finish, section or shared archive");

    const GameAssetArchive large(romfs, "RoomMdlFloor8x8"), split(romfs, "RoomMdlFloor10x6");
    const GameAssetArchive floor_finish(romfs, "RoomTexFloorCommon00");
    if (large.home_room_probe_surface({"RoomMdlFloor8x8", "RoomTexFloorCommon00", 1, {8, 8}}, floor_finish, shared) ||
        large.home_room_probe_surface({"RoomMdlFloor8x8", "RoomTexFloorCommon00", 1, {6, 8}, Ao::floor_8x8}, floor_finish, shared) ||
        large.home_room_probe_surface({"RoomMdlFloor8x8", "RoomTexFloorCommon00", 0, {8, 8}, Ao::floor_8x8}, floor_finish, shared) ||
        split.home_room_probe_surface({"RoomMdlFloor10x6", "RoomTexFloorCommon00", 0, {10, 6}, Ao::floor_10x6}, floor_finish, shared) ||
        split.home_room_probe_surface({"RoomMdlFloor10x6", "RoomTexFloorCommon00", 2, {10, 6}, Ao::floor_10x6}, floor_finish, shared))
        throw std::runtime_error("Home probe admitted an unselected AO, mismatched floor, or split floor");
}

void check_home_room_probe_shell(const std::filesystem::path& romfs) {
    using namespace native_scene;
    using Profile = HomeRoomProbeShellProfile;
    using Ao = HomeRoomProbeFloorAo;
    struct Fixture {
        const char* model;
        const char* shape_name;
        const char* finish;
        uint32_t shape, indices;
        Profile profile;
        bool mix_clamp;
        std::array<uint16_t, 2> size{6, 6};
        Ao floor_ao{};
        uint32_t ao_width{768}, ao_height{768};
    };
    constexpr Fixture fixtures[]{
        {"RoomMdlCeling6x6", "Celing__mDummyCeling", "RoomTexWallCountry03", 0, 6, Profile::ceiling, false},
        {"RoomMdlCeling4x4", "Celing__mDummyCeling", "RoomTexWallCountry03", 0, 6, Profile::ceiling, false,
            {4, 4}, Ao::floor_8x8, 1024, 1024},
        {"RoomMdlCeling6x8", "Celing__mDummyCeling", "RoomTexWallCountry03", 0, 6, Profile::ceiling, false,
            {6, 8}, Ao::floor_8x8, 1024, 1024},
        {"RoomMdlCeling8x8", "Celing__mDummyCeling", "RoomTexWallCountry03", 0, 6, Profile::ceiling, false,
            {8, 8}, Ao::floor_8x8, 1024, 1024},
        {"RoomMdlCeling10x6", "Celing__mDummyCeling", "RoomTexWallCountry03", 0, 6, Profile::ceiling, false,
            {10, 6}, Ao::floor_10x6, 1280, 768},
        {"RoomMdlEntranceNml2m", "Celing__mDummyCeling", "RoomTexWallCountry03", 0, 12, Profile::entrance_ceiling, false},
        {"RoomMdlEntranceNml2m", "Landing__mDummyLanding", "RoomTexWallCountry03", 1, 60, Profile::landing, true},
        {"RoomMdlEntranceBothCover", "polySurface2__mDummyLanding", nullptr, 0, 84, Profile::landing, true},
        {"RoomMdlWindowSquareCrossWood03", "cross00__mFrame", nullptr, 1, 282, Profile::window_frame, false},
        {"RoomMdlWindowSquareCrossWood03", "Glass__mGlass", nullptr, 0, 24, Profile::window_glass, false},
        {"RoomMdlCurtainNml", "CurtainNml__mDummyCurtain", "RoomTexCurtainNmlCheck02", 0, 1188, Profile::curtain, false},
    };
    const GameAssetArchive shared(romfs, "RoomTexShareTexture"), ceiling_finish(romfs, "RoomTexCelingWood00");
    for (const auto& fixture : fixtures) {
        const GameAssetArchive shell(romfs, fixture.model);
        std::optional<GameAssetArchive> finish;
        if (fixture.finish) finish.emplace(romfs, fixture.finish);
        const bool ceiling = fixture.profile == Profile::ceiling || fixture.profile == Profile::entrance_ceiling;
        const bool landing = fixture.profile == Profile::landing;
        const bool colors = fixture.profile == Profile::entrance_ceiling || landing;
        const bool curtain = fixture.profile == Profile::curtain;
        const bool glass = fixture.profile == Profile::window_glass;
        const HomeRoomProbeShellKey key{{fixture.model, fixture.finish ? fixture.finish : "", fixture.shape,
                                         fixture.size, fixture.floor_ao},
                                         ceiling ? "RoomTexCelingWood00" : ""};
        const auto source = shell.home_room_probe_shell(key, ceiling || landing ? &shared : nullptr,
                                                      finish ? &*finish : nullptr, ceiling ? &ceiling_finish : nullptr);
        if (!source || source->profile != fixture.profile)
            throw std::runtime_error("Missing verified home probe shell source for " + key.section.model + " " + fixture.shape_name);
        const auto& mesh = source->mesh;
        const auto original = shell.mesh(fixture.model, fixture.shape_name, true);
        if (mesh.indices.size() != fixture.indices || mesh.positions != original.positions || mesh.indices != original.indices ||
            mesh.texcoords != original.texcoords || !mesh.front_faces_only || mesh.alpha_blend != glass ||
            mesh.surface_normals.size() != mesh.positions.size() || mesh.surface_tangents.size() != mesh.positions.size() ||
            source->secondary_texcoords.size() != (ceiling ? mesh.positions.size() : 0u) ||
            source->vertex_colors.size() != (colors ? mesh.positions.size() : 0u))
            throw std::runtime_error("Home probe shell geometry or input lanes changed");
        if ((curtain && (mesh.skin.size() != mesh.positions.size() || source->bindings.size() != 9 ||
                         mesh.joint_count != source->bindings.size())) ||
            (!curtain && (!mesh.skin.empty() || !source->bindings.empty() || mesh.joint_count)))
            throw std::runtime_error("Home probe lost curtain skin bindings or skinned a rigid section");
        if (!source->maps[0].bc1 || !source->maps[0].srgb || !source->maps[1].bc5_signed ||
            source->maps[2].bc7 != curtain || source->maps[2].bc1 == curtain || source->maps[2].srgb ||
            source->maps[2].clamp_v != fixture.mix_clamp)
            throw std::runtime_error("Home probe lost original shell texture encodings or addressing");
        for (const auto& map : source->maps)
            if (!map.anisotropic_4x || !valid_texture_mips(map) ||
                map.lower_mips.size() + 1 != std::bit_width(std::max(map.width, map.height)))
                throw std::runtime_error("Home probe lost original shell mip levels");
        if (ceiling && (source->maps[0].width != 256 || source->maps[1].width != 1024 || source->maps[2].width != 1024))
            throw std::runtime_error("Ceiling did not join wall albedo with its own finish maps");
        if (source->occlusion.has_value() != (ceiling || landing) || source->opacity.has_value() != glass)
            throw std::runtime_error("Home probe did not bind its exact BC4 auxiliary map");
        if (source->occlusion && (source->occlusion->width != (ceiling ? fixture.ao_width : 2048u) ||
                                  source->occlusion->height != (ceiling ? fixture.ao_height : 1024u) ||
                                  source->occlusion->mips.size() != std::bit_width(
                                      std::max(source->occlusion->width, source->occlusion->height))))
            throw std::runtime_error("Home probe shell read the wrong shared AO mip chain");
        if (fixture.floor_ao == Ao::floor_10x6) {
            const auto u = [](const auto& uv) { return uv[0]; };
            const auto corners = std::ranges::minmax_element(source->secondary_texcoords, {}, u);
            constexpr std::array<uint8_t, 8> first_block{0x3f, 0x3d, 0x01, 0x49, 0x32, 0x20, 0x08, 0x80};
            if (u(*corners.min) != -.125f || u(*corners.max) != 1.125f ||
                !std::ranges::equal(std::span(source->occlusion->mips.front()).first(8), first_block))
                throw std::runtime_error("Home probe widened ceiling lost original half-precision UVs or rectangular AO");
        }
        if (source->opacity && (source->opacity->width != 256 || source->opacity->height != 256 ||
                                source->opacity->mips.size() != 9 || source->tex_srt0_and_1[1].angle == 0.f))
            throw std::runtime_error("Home probe glass lost original opacity or texture rotation");
    }
    const GameAssetArchive ceiling(romfs, "RoomMdlCeling6x6"), wall_finish(romfs, "RoomTexWallCountry03");
    const HomeRoomProbeShellKey key{{"RoomMdlCeling6x6", "RoomTexWallCountry03", 0, {6, 6}}, "RoomTexCelingWood00"};
    if (ceiling.home_room_probe_shell(key, &shared, &wall_finish) ||
        ceiling.home_room_probe_shell(key, &shared, &wall_finish, &wall_finish) ||
        ceiling.home_room_probe_shell(key, nullptr, &wall_finish, &ceiling_finish))
        throw std::runtime_error("Home probe substituted a missing or wrong ceiling finish");
    const GameAssetArchive large(romfs, "RoomMdlCeling8x8");
    const HomeRoomProbeShellKey missing_ao{{"RoomMdlCeling8x8", "RoomTexWallCountry03", 0, {8, 8}}, "RoomTexCelingWood00"};
    const HomeRoomProbeShellKey wrong_size{{"RoomMdlCeling8x8", "RoomTexWallCountry03", 0, {8, 6}, Ao::floor_8x8},
                                          "RoomTexCelingWood00"};
    if (large.home_room_probe_shell(missing_ao, &shared, &wall_finish, &ceiling_finish) ||
        large.home_room_probe_shell(wrong_size, &shared, &wall_finish, &ceiling_finish))
        throw std::runtime_error("Home probe admitted an unselected ceiling AO or mismatched ceiling layout");
}

void check_furniture_view_glass(const std::filesystem::path& romfs) {
    using namespace native_scene;
    struct Pane {
        const char* model;
        uint32_t bones, indices, normal_size, levels;
        float exponent, gain;
        bool remake;
    };
    constexpr Pane panes[]{
        {"FtrServer", 1, 6, 6, 3, 1.f, .002f, false},
        {"FtrAfternoonteaset", 1, 288, 96, 7, 2.f, .75f, true},
        {"FtrDisplayClothesGlass", 1, 186, 192, 8, 10.f, 2.f, true},
        {"FtrCuteClockW", 3, 54, 128, 8, 2.f, -1.f, true},
        {"FtrArtTableM", 1, 1752, 240, 8, 0.f, 0.f, true},
    };
    for (const auto& pane : panes) {
        const GameAssetArchive archive(romfs, pane.model);
        const std::string name = pane.model;
        const std::string remake = pane.remake ? name + "ReBody0" : std::string{};
        const auto result = archive.furniture(pane.model, pane.bones, {remake}, {});
        if (!result) throw std::runtime_error("Missing furniture glass model for " + name);
        const auto& meshes = result->scene.meshes;
        const auto is_glass = [](const Mesh& mesh) { return mesh.soft_depth && mesh.soft_depth->view_glass; };
        const auto mesh = std::ranges::find_if(meshes, is_glass);
        if (mesh == meshes.end() || std::ranges::count_if(meshes, is_glass) != 1 ||
            mesh->indices.size() != pane.indices || !mesh->alpha_blend || mesh->alpha_cutoff || !mesh->texture ||
            mesh->surface_normals.size() != mesh->positions.size() ||
            mesh->surface_tangents.size() != mesh->positions.size())
            throw std::runtime_error("Missing authored translucent geometry or basis for " + name);
        const auto& material = *mesh->soft_depth->view_glass;
        const auto& normal = result->scene.textures.at(material.normal);
        if (material.exponent != pane.exponent || material.gain != pane.gain || material.alpha_scale != 1.f ||
            !normal.bc5_signed || normal.width != pane.normal_size || normal.height != pane.normal_size ||
            normal.lower_mips.size() + 1 != pane.levels)
            throw std::runtime_error("Missing authored opacity response or signed normal mips for " + name);
        if (name == "FtrServer") {
            const auto& base = result->scene.textures.at(*mesh->texture);
            for (size_t alpha = 3; alpha < base.rgba.size(); alpha += 4)
                if (base.rgba[alpha] != 0) throw std::runtime_error("Server glass lost its clear authored mask");
        }
    }
    const GameAssetArchive arcade(romfs, "FtrArcadegameFight");
    const auto result = arcade.furniture("FtrArcadegameFight", 2, {}, {});
    if (!result || std::ranges::any_of(result->scene.meshes, [](const Mesh& mesh) {
            return mesh.soft_depth && mesh.soft_depth->view_glass;
        }))
        throw std::runtime_error("Mode-16 arcade glass was incorrectly admitted to the mode-13 material");
}

void check_resident_services_decorations(const std::filesystem::path& romfs) {
    using namespace native_scene;
    constexpr uint64_t readiness_opacity[]{
        0x61224f3ce9a9a297ull, 0x9c649607895c5517ull, 0xa7981dff70056cf9ull, 0x6c32e4d79dd2d7b0ull,
        0x23485534abf6e9e9ull, 0x7b388ff87afd1fc7ull, 0x89afe1784b798d38ull, 0xaf63e64c8601fd8aull,
    };
    constexpr uint64_t toy_day_opacity[]{
        0xcfb10590fea03096ull, 0x822838583e08d1d4ull, 0x40f005e01746efc9ull, 0x3335911df3d445d7ull,
        0x3b2922c73185f0e7ull, 0xb276474d7aae79c4ull, 0x081317780226ae2cull, 0xaf63dc4c8601ec8cull,
    };
    constexpr uint64_t hanging_opacity[]{
        0x3e9bae22bf83ca68ull, 0x23b3959c3573b4daull, 0x1b882f9df6df586cull, 0xc351633d2574de59ull,
        0x55f975342dbacf04ull, 0x0ea381701e105e66ull, 0xe1f82d0713ad697full, 0xbb37348319051edeull,
        0xe31a0e02f177c011ull, 0xaf64144c86024bb4ull,
    };
    struct Shape {
        std::string_view name;
        std::array<size_t, 4> bone_vertices;
        std::span<const uint64_t> opacity;
        bool front_only{};
    };
    const Shape readiness[]{
        {"Ball10_1__mLeaf", {}, readiness_opacity},
        {"Ball1_1__mBody", {}, {}},
        {"Leaf3_1__mLeaf", {}, readiness_opacity},
    };
    const Shape toy_day[]{
        {"Ball1__mBody", {0, 2078, 0, 0}, {}},
        {"EvtobjChristmasDecorations_Ball10_1__mLeaf", {0, 897, 0, 0}, toy_day_opacity},
        {"EvtobjChristmasDecorations_Leaf3_1__mLeaf", {0, 80, 0, 0}, toy_day_opacity},
        {"LineL__mEvtobjChristmasKazari", {0, 521, 0, 0}, {}, true},
        {"nukiL__mEvtobjChristmasGarland", {0, 20, 12, 8}, hanging_opacity},
    };
    constexpr Shape door[]{{"DoorL__mDoor", {0, 618, 618, 0}, {}}};
    struct Fixture {
        std::string_view archive, model;
        uint32_t bones;
        std::span<const Shape> shapes;
    };
    const Fixture fixtures[]{
        {"EvtobjChristmasDecorations", "EvtobjChristmasDecorations", 1, readiness},
        {"EvtobjChristmasGarland", "EvtobjChristmasGarland", 4, toy_day},
        {"StrcOfficeA01", "StrcOfficeA01Door0", 3, door},
    };
    constexpr BoneMatrix identity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    for (const auto& fixture : fixtures) {
        const GameAssetArchive asset(romfs, fixture.archive);
        const auto check_shape = [&](const Shape& shape, const DecodedGameModel& model, size_t index) {
            const auto& mesh = model.scene.meshes[index];
            const auto original = asset.mesh(fixture.model, shape.name, true);
            if (mesh.positions != original.positions || mesh.indices != original.indices ||
                (fixture.bones == 1 ? !mesh.skin.empty() : mesh.skin.size() != original.positions.size()))
                throw std::runtime_error("Resident Services geometry lost its authored placement for " + std::string(shape.name));
            std::array<size_t, 4> bone_vertices{};
            for (const auto& vertex : mesh.skin) {
                const auto& binding = model.bindings.at(vertex.joints.front());
                if (vertex.weights.front() != 255 || binding.inverse != identity)
                    throw std::runtime_error("Resident Services geometry lost its direct bone attachment for " + std::string(shape.name));
                ++bone_vertices.at(binding.bone);
            }
            if (bone_vertices != shape.bone_vertices)
                throw std::runtime_error("Resident Services geometry uses different placement bones for " + std::string(shape.name));
            const auto cutoff = !shape.opacity.empty() ? std::optional{0.5f} :
                shape.front_only ? std::optional{0.f} : std::nullopt;
            if (!mesh.rigid_wave || mesh.alpha_blend || mesh.alpha_cutoff != cutoff ||
                mesh.front_faces_only != shape.front_only)
                throw std::runtime_error("Resident Services surface lost its authored wave or opacity for " +
                                         std::string(shape.name));
            const auto& texture = model.scene.textures.at(mesh.texture.value());
            if (texture.anisotropic_4x != !shape.opacity.empty())
                throw std::runtime_error("Resident Services surface lost its authored cutout sampler for " +
                                         std::string(shape.name));
            if (shape.name == "LineL__mEvtobjChristmasKazari") {
                constexpr std::array<uint8_t, 4> ribbon_colors[]{
                    {165, 65, 57, 255}, {165, 60, 49, 255}, {165, 44, 33, 255}, {165, 36, 24, 255},
                    {165, 32, 8, 255}, {140, 28, 8, 255}, {132, 52, 16, 255}, {115, 81, 57, 255},
                };
                if (texture.width != 256 || texture.height != 256 || !valid_texture_mips(texture) ||
                    texture.lower_mips.size() != std::size(ribbon_colors))
                    throw std::runtime_error("Resident Services ribbon lost its authored color mip chain");
                for (size_t i = 0; i < std::size(ribbon_colors); ++i)
                    if (!std::ranges::equal(ribbon_colors[i], std::span(texture.lower_mips[i]).first<4>()))
                        throw std::runtime_error("Resident Services ribbon lost its authored mip colors");
                return;
            }
            if (!valid_texture_mips(texture) ||
                (shape.opacity.empty() ? !texture.lower_mips.empty() :
                 texture.lower_mips.size() + 1 != shape.opacity.size() ||
                 opacity_hash(texture.rgba) != shape.opacity.front() ||
                 !std::ranges::equal(texture.lower_mips, shape.opacity.subspan(1), {}, opacity_hash)))
                throw std::runtime_error("Resident Services opacity mip levels differ for " + std::string(shape.name));
        };
        const auto decoded = asset.field_model(fixture.model, fixture.bones, {}, {});
        if (!decoded || decoded->scene.meshes.size() != fixture.shapes.size())
            throw std::runtime_error("Missing Resident Services sections for " + std::string(fixture.model));
        for (size_t i = 0; i < fixture.shapes.size(); ++i) check_shape(fixture.shapes[i], *decoded, i);
        if (fixture.model == "EvtobjChristmasGarland") {
            constexpr size_t ribbon_index = 3;
            const auto ribbon = asset.field_model(fixture.model, fixture.bones, {}, {}, 1u << ribbon_index);
            if (!ribbon || ribbon->scene.meshes.size() != 1)
                throw std::runtime_error("Resident Services visibility mask lost the Toy Day ribbon");
            check_shape(toy_day[ribbon_index], *ribbon, 0);
        }
    }

    const WorldMeshRecipe facade{
        .archive = "StrcOfficeA01", .model = "StrcOfficeA01", .shape = "EntranceParts01_low__mWall",
        .material = {.color = WorldTextureSource{"StrcOfficeA01", "mWall_Alb"}},
    };
    const auto shell = GameWorldAssets(romfs).decode(facade);
    if (shell.meshes.size() != 1 || !shell.meshes.front().rigid_wave)
        throw std::runtime_error("Resident Services facade lost its authored wave setting");
}

void check_bulletin_birds(const std::filesystem::path& romfs) {
    struct Bird {
        const char* model;
        unsigned bones;
        std::span<const std::string_view> shapes;
    };
    constexpr std::array<std::string_view, 3> day{"Beak__mBody", "Body__mEye", "Wing__mBody"};
    constexpr std::array<std::string_view, 2> night{"Body__mBody", "Wing__mBody"};
    const Bird birds[]{
        {"BbsBirdDay", 22, day}, {"BbsBirdDayWherearen", 22, day},
        {"BbsBirdNight", 20, night}, {"BbsBirdNightWherearen", 20, night},
    };
    for (const auto& bird : birds) {
        const native_scene::GameAssetArchive asset(romfs, bird.model);
        const uint32_t mask = (1u << bird.shapes.size()) - 1;
        const auto model = asset.field_model(bird.model, bird.bones, {}, {}, mask);
        const auto wings = asset.field_model(bird.model, bird.bones, {}, {}, 1u << (bird.shapes.size()-1));
        if (!model || !wings || model->scene.meshes.size() != bird.shapes.size() ||
            wings->scene.meshes.size() != 1 || model->bindings.empty())
            throw std::runtime_error(std::string("Bulletin bird lost its live sections or bone bindings for ") + bird.model);
        for (size_t i = 0; i < bird.shapes.size(); ++i) {
            const auto original = asset.mesh(bird.model, bird.shapes[i], true);
            const auto& mesh = model->scene.meshes[i];
            if (!mesh.texture || mesh.alpha_blend || mesh.alpha_cutoff != 0.f || !mesh.front_faces_only || !mesh.rigid_wave ||
                mesh.positions != original.positions || mesh.indices != original.indices ||
                mesh.skin.size() != mesh.positions.size())
                throw std::runtime_error(std::string("Bulletin bird lost its authored surface for ") + bird.model);
        }
        const auto& wing = wings->scene.meshes.front();
        if (wing.positions != model->scene.meshes.back().positions || wing.indices != model->scene.meshes.back().indices)
            throw std::runtime_error(std::string("Bulletin bird visibility mask did not retain the wing for ") + bird.model);
    }
}

void check_swimming_fish(const std::filesystem::path& romfs) {
    constexpr std::pair<const char*, uint32_t> models[]{
        {"FishShadowSS", 3}, {"FishShadowS", 3}, {"FishShadowM", 3}, {"FishShadowL", 4},
        {"FishShadowLL", 4}, {"FishShadowLLL", 4}, {"FishShadowJ", 4}, {"FishShadowK", 4},
        {"FishShadowU", 6}, {"FishShadowSSSea", 3}, {"FishShadowSSea", 3}, {"FishShadowMSea", 3},
        {"FishShadowLSea", 4}, {"FishShadowLLSea", 4}, {"FishShadowLLLSea", 4},
    };
    for (const auto& [model, bones] : models) {
        const native_scene::GameAssetArchive archive(romfs, model);
        const auto decoded = archive.field_model(model, bones, {}, {}, 1);
        if (!decoded || decoded->scene.meshes.size() != 1 || decoded->bindings.size() < 2 ||
            !decoded->scene.textures.empty() || archive.field_model(model, bones, {}, {}, 2))
            throw std::runtime_error(std::string("Fish lost its authored bone layout or visibility for ") + model);
        const auto& mesh = decoded->scene.meshes.front();
        if (!mesh.water_mask || !native_scene::valid_water_mesh(mesh) || mesh.skin.size() != mesh.positions.size())
            throw std::runtime_error(std::string("Fish lost its authored water mask for ") + model);
    }
}

void check_caught_fish(const std::filesystem::path& romfs) {
    struct Fish { const char* model; const char* shape; uint32_t bones; };
    constexpr Fish species[]{
        {"FishFuna", "FishFuna__mFuna", 5}, {"FishKoi", "FishKoi__mKoi", 7}, {"FishDojou", "FishDojou__mDojou", 5},
    };
    if (native_scene::caught_fish_model("FishFunaMuseum") || native_scene::caught_fish_model("FishShadowS"))
        throw std::runtime_error("Catch model selection included a museum fish or a fish shadow");
    for (const auto& [model, shape, bones] : species) {
        const native_scene::GameAssetArchive archive(romfs, model);
        const auto decoded = archive.field_model(model, bones, {}, {}, 1);
        if (!decoded || decoded->scene.meshes.size() != 1 || decoded->bindings.size() < 2)
            throw std::runtime_error(std::string("Catch lost the evaluated skeleton or visibility for ") + model);
        const auto original = archive.mesh(model, shape, true);
        const auto& mesh = decoded->scene.meshes.front();
        if (!mesh.texture || mesh.water_mask || mesh.skin.size() != mesh.positions.size() ||
            mesh.positions != original.positions || mesh.indices != original.indices)
            throw std::runtime_error(std::string("Catch lost the original textured geometry for ") + model);
    }
}

void check_diving_creatures(const std::filesystem::path& romfs) {
    constexpr std::array creatures{std::pair{"DiveFishWakame", 5u}, std::pair{"DiveFishMizukurage", 6u}};
    for (const auto& [model, bones] : creatures) {
        const native_scene::GameAssetArchive asset(romfs, model);
        const auto decoded = asset.field_model(model, bones, {}, {}, 1);
        if (!decoded || decoded->scene.meshes.size() != 1 || decoded->scene.textures.size() != 1)
            throw std::runtime_error("Missing authored sea creature catch model");
        const auto& mesh = decoded->scene.meshes.front();
        if (std::string_view(model) == "DiveFishMizukurage" && (!mesh.alpha_cutoff || mesh.skin.empty()))
            throw std::runtime_error("Jellyfish catch lost its authored cutout or skeletal influences");
    }
}

void check_wild_insects(const std::filesystem::path& romfs) {
    struct Insect {
        const char* model;
        unsigned bones, shapes;
        bool front_only, has_cutouts;
    };
    constexpr Insect insects[]{
        {"InsectMonshirocho", 7, 1, true, true}, {"InsectAosujiageha", 7, 1, false, true},
        {"InsectAgehacho", 7, 1, false, true}, {"InsectShoryobatta", 12, 2, false, true},
        {"InsectFunamushiField", 7, 1, false, false}, {"InsectDangomushi", 9, 1, false, false},
    };
    for (const auto& insect : insects) {
        const native_scene::GameAssetArchive archive(romfs, insect.model);
        const auto full = archive.field_model(insect.model, insect.bones, {}, {}, (1u << insect.shapes) - 1);
        const auto body = archive.field_model(insect.model, insect.bones, {}, {}, 1);
        if (!full || !body || full->scene.meshes.size() != insect.shapes || body->scene.meshes.size() != 1 ||
            full->bindings.empty() || body->scene.meshes.front().indices != full->scene.meshes.front().indices)
            throw std::runtime_error(std::string("Wild insect lost its bone bindings or live shape mask for ") + insect.model);
        for (const auto& mesh : full->scene.meshes) {
            if (!mesh.texture || mesh.alpha_cutoff != 0.5f || mesh.alpha_blend || !mesh.rigid_wave ||
                mesh.front_faces_only != insect.front_only || mesh.skin.size() != mesh.positions.size())
                throw std::runtime_error(std::string("Wild insect lost its authored cutout state for ") + insect.model);
            const auto& texels = full->scene.textures.at(*mesh.texture).rgba;
            bool covered = false, cutout = false;
            for (size_t pixel = 3; pixel < texels.size(); pixel += 4) {
                covered |= texels[pixel] >= 128;
                cutout |= texels[pixel] < 128;
            }
            if (!covered || (insect.has_cutouts && !cutout))
                throw std::runtime_error(std::string("Wild insect lost its opacity map for ") + insect.model);
        }
    }
}

void check_seasonal_collectibles(const std::filesystem::path& romfs) {
    struct Collectible { std::string_view model, shape; bool has_cutouts; };
    constexpr Collectible collectibles[]{
        {"InsectAutumnLeaf", "pPlane1__mAutumnLeaf", true},
        {"InsectFeatherRainbow", "InsectFeatherRainbow__mFeatherRainbow", false},
        {"InsectSakurapetal", "pPlane1__mSakurapetal", true},
        {"InsectSnowCrystal", "body2__mSnowCrystal", false},
        {"InsectSnowCrystalLarge", "body2_1__mSnowCrystal", false},
    };
    constexpr native_scene::BoneMatrix identity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    for (const auto& [name, shape, has_cutouts] : collectibles) {
        const native_scene::GameAssetArchive archive(romfs, name);
        const auto decoded = archive.field_model(name, 2, {}, {}, 1);
        if (!native_scene::field_model_visibility(name) || !decoded || decoded->bindings.empty() ||
            decoded->scene.meshes.size() != 1)
            throw std::runtime_error("Missing live seasonal collectible " + std::string(name));
        const auto original = archive.mesh(name, shape, true);
        const auto& mesh = decoded->scene.meshes.front();
        if (mesh.positions != original.positions || mesh.indices != original.indices || !mesh.texture ||
            mesh.skin.size() != mesh.positions.size() || mesh.alpha_cutoff != 0.5f || mesh.alpha_blend ||
            mesh.front_faces_only || !mesh.rigid_wave)
            throw std::runtime_error("Seasonal collectible lost its original pose or cutout " + std::string(name));
        for (const auto& vertex : mesh.skin) {
            const auto& binding = decoded->bindings.at(vertex.joints.front());
            if (vertex.weights.front() != 255 || binding.bone != 1 || binding.inverse != identity)
                throw std::runtime_error("Seasonal collectible lost its animated bone " + std::string(name));
        }
        const auto& pixels = decoded->scene.textures.at(*mesh.texture).rgba;
        bool visible = false, cutout = false;
        for (size_t i = 3; i < pixels.size(); i += 4) {
            visible |= pixels[i] >= 128;
            cutout |= pixels[i] < 128;
        }
        if (!visible || cutout != has_cutouts)
            throw std::runtime_error("Seasonal collectible lost its authored opacity " + std::string(name));
    }
}

void check_wisp_shells(const std::filesystem::path& romfs) {
    using namespace native_scene;
    constexpr auto name = field_wisp_model;
    const GameAssetArchive archive(romfs, name);
    const auto combined = archive.field_model(name, 2, {}, {}, 3);
    if (!combined || combined->scene.meshes.size() != 2 || combined->scene.textures.size() != 5 ||
        combined->attachment != 1 || !combined->bindings.empty())
        throw std::runtime_error("Wisp spirit lost a shell or its evaluated skeleton attachment");

    constexpr std::array shapes{"Inside__mYutaro", "Outside__mYutaroOut"};
    for (uint32_t i = 0; i < shapes.size(); ++i) {
        const auto& mesh = combined->scene.meshes[i];
        const auto source = archive.mesh(name, shapes[i], true);
        const auto separate = archive.field_model(name, 2, {}, {}, 1u << i);
        if (!mesh.wisp || !mesh.texture || mesh.positions != source.positions || mesh.indices != source.indices ||
            mesh.texcoords != source.texcoords || mesh.indices.size() != 648 ||
            mesh.surface_normals.size() != mesh.positions.size() || mesh.surface_tangents.size() != mesh.positions.size() ||
            mesh.alpha_blend != (i == 0) || mesh.alpha_cutoff || mesh.joint_count || !separate ||
            separate->attachment != 1 || separate->scene.meshes.size() != 1 ||
            separate->scene.meshes.front().positions != mesh.positions)
            throw std::runtime_error("Wisp spirit lost its authored shell geometry, winding or visibility");
        const auto& wisp = *mesh.wisp;
        if (!combined->scene.textures.at(*mesh.texture).srgb || !combined->scene.textures.at(wisp.normal).bc5_signed ||
            wisp.occlusion.has_value() != (i == 1) || wisp.emission != std::array{0.08f, 0.86f, 1.f} ||
            wisp.rim_power != 1.33f || wisp.intensity != 1.3f ||
            (wisp.occlusion && combined->scene.textures.at(*wisp.occlusion).width != 128))
            throw std::runtime_error("Wisp spirit lost a material map or its authored emission constants");
    }

    const auto flame = GameReactionArchive(romfs).decode(wisp_flame::model, 0, 0);
    if (flame.meshes.size() != 1 || flame.textures.size() != 3)
        throw std::runtime_error("Wisp flame did not decode from the game archive");
    const auto& shape = flame.meshes.front();
    if (!shape.alpha_blend || !shape.soft_depth || !shape.soft_depth->wisp_flame || !shape.texture ||
        shape.soft_depth->fade_range != 1.f || shape.soft_depth->alpha_reference != 0.f ||
        shape.positions.size() != 121 || shape.indices.size() != 600 || shape.texcoords.size() != 121)
        throw std::runtime_error("Wisp flame lost its curved mesh or soft depth");
    const auto& maps = *shape.soft_depth->wisp_flame;
    const auto texture_matches = [&](uint32_t slot, uint32_t width, uint32_t height, size_t mips, bool srgb, bool clamp) {
        const auto& image = flame.textures.at(slot);
        return image.width == width && image.height == height && image.srgb == srgb && image.clamp == clamp &&
               !image.repeat_v && image.lower_mips.size() == mips && valid_texture_mips(image);
    };
    if (!texture_matches(*shape.texture, 256, 384, 8, true, true) ||
        !texture_matches(maps.pattern, 128, 128, 7, false, false) ||
        !texture_matches(maps.gradation, 64, 64, 6, false, true))
        throw std::runtime_error("Wisp flame lost its authored sampler or mip chain");
}


void check_feather_palette(const std::filesystem::path& romfs) {
    constexpr auto model = native_scene::field_feather_model;
    const native_scene::GameAssetArchive archive(romfs, model);
    const auto decoded = archive.field_model(model, 2, {}, {}, 1);
    if (!decoded || decoded->attachment != 1 || !decoded->bindings.empty() ||
        decoded->scene.meshes.size() != 1 || decoded->scene.textures.size() != 2)
        throw std::runtime_error("Ordinary feather lost its evaluated bone attachment or palette textures");
    const auto& mesh = decoded->scene.meshes.front();
    const auto authored = archive.mesh(model, "InsectFeather__mFeather", true);
    if (mesh.positions != authored.positions || mesh.indices != authored.indices || mesh.texcoords != authored.texcoords ||
        mesh.joint_count || !mesh.front_faces_only || !mesh.rigid_wave || mesh.alpha_blend || mesh.alpha_cutoff ||
        !mesh.foliage || !native_scene::valid_foliage_textures(*mesh.foliage, decoded->scene.textures))
        throw std::runtime_error("Ordinary feather lost its authored geometry or material");
    const auto& palette = decoded->scene.textures.at(mesh.foliage->gradient);
    constexpr std::array<uint8_t, 4> colors[]{
        {195, 118, 0, 255}, {22, 125, 200, 255}, {110, 171, 0, 255}, {213, 87, 163, 255},
    };
    for (size_t row = 0; row < std::size(colors); ++row) {
        const auto pixel = std::span(palette.rgba).subspan((row * 64 + 32) * 4, 4);
        if (!std::ranges::equal(pixel, colors[row]) ||
            !native_scene::field_feather_palette_row((static_cast<float>(row) + 0.5f) / 16.f))
            throw std::runtime_error("Ordinary feather lost an authored palette row");
    }
}

void check_snowballs(const std::filesystem::path& romfs) {
    struct Fixture { std::string_view name; size_t vertices, indices; };
    constexpr Fixture fixtures[]{
        {"SnowBall", 481, 2304}, {"SnowBallFaceC", 584, 2826}, {"SnowBall1Day", 626, 3360},
        {"SnowBall2Day", 678, 3450}, {"SnowBall3Day", 685, 3348},
    };
    for (const auto& [name, vertices, indices] : fixtures) {
        const native_scene::GameAssetArchive archive(romfs, name);
        const auto result = archive.field_model(name, 1, {}, {}, 1);
        if (!result || result->scene.meshes.size() != 1 || !result->bindings.empty())
            throw std::runtime_error("Missing live snowball model " + std::string(name));
        const auto& mesh = result->scene.meshes.front();
        if (mesh.positions.size() != vertices || mesh.indices.size() != indices || !mesh.texture ||
            !mesh.skin.empty() || mesh.alpha_blend || mesh.alpha_cutoff != 0.f ||
            !mesh.front_faces_only || !mesh.rigid_wave)
            throw std::runtime_error("Snowball lost its authored geometry, facing or drum setting " + std::string(name));
    }
}

void check_furniture_cutouts(const std::filesystem::path& romfs) {
    struct Fixture {
        std::string_view model, variant;
        uint32_t bones;
        size_t section;
        bool front_only;
        bool blend;
    };
    constexpr Fixture fixtures[]{
        {"FtrCarnation", {}, 7, 0, true, false},
        {"FtrCarnation", {}, 7, 1, false, false},
        {"FtrBonsaiPine", {}, 1, 1, false, false},
        {"FtrSanrioMymDresser", {}, 1, 0, true, false},
        {"FtrCarExpensive", "FtrCarExpensiveReBody0", 6, 2, false, true},
    };
    for (const auto& fixture : fixtures) {
        const native_scene::GameAssetArchive archive(romfs, fixture.model);
        const auto decoded = archive.furniture(fixture.model, fixture.bones, {fixture.variant}, {});
        if (!decoded || decoded->scene.meshes.size() <= fixture.section)
            throw std::runtime_error("Missing furniture cutout for " + std::string(fixture.model));
        const auto& mesh = decoded->scene.meshes[fixture.section];
        const auto cutoff = fixture.blend ? std::nullopt : std::optional{0.5f};
        if (!mesh.texture || mesh.alpha_cutoff != cutoff || mesh.alpha_blend != fixture.blend ||
            mesh.front_faces_only != fixture.front_only)
            throw std::runtime_error("Furniture cutout lost its authored mask or face direction for " + std::string(fixture.model));
        const auto& pixels = decoded->scene.textures.at(*mesh.texture).rgba;
        const auto texels = std::views::iota(size_t{0}, pixels.size() / 4);
        const uint8_t transparent_limit = fixture.blend ? 255 : 128;
        const uint8_t visible_minimum = fixture.blend ? 1 : 128;
        if (!std::ranges::any_of(texels, [&](size_t i) { return pixels[4 * i + 3] < transparent_limit; }) ||
            !std::ranges::any_of(texels, [&](size_t i) { return pixels[4 * i + 3] >= visible_minimum; }))
            throw std::runtime_error("Furniture cutout lost its coverage for " + std::string(fixture.model));
    }
}

void check_furniture_uvs(const std::filesystem::path& romfs) {
    struct Fixture {
        std::string_view model, shape, body, fabric;
        uint32_t bones, section;
        std::array<float, 2> first_uv;
    };
    constexpr Fixture fixtures[]{
        {"FtrBottlePlastic", "Cap_low__mReFabric", "FtrBottlePlasticReBody0", "FtrBottlePlasticReFabric0",
         1, 2, {2.5f, 0.5f}},
        {"FtrArtChairS", "Inside_low__mReFabric", "FtrArtChairSReBody0", "FtrArtChairSReFabric0",
         1, 0, {4084.f / 65535.f, 31343.f / 65535.f}},
        {"FtrLoom", "Omote_00_low__mReFabric", {}, "FtrLoomReFabric0",
         7, 1, {59893.f / 65535.f, 10893.f / 65535.f}},
    };
    for (const auto& fixture : fixtures) {
        const native_scene::GameAssetArchive archive(romfs, fixture.model);
        const auto decoded = archive.furniture(fixture.model, fixture.bones, {fixture.body}, {fixture.fabric});
        const auto source = archive.mesh(fixture.model, fixture.shape, true);
        if (!decoded || decoded->scene.meshes.size() <= fixture.section)
            throw std::runtime_error("Missing furniture remake surface for " + std::string(fixture.model));
        const auto& mesh = decoded->scene.meshes[fixture.section];
        if (mesh.positions != source.positions || mesh.texcoords == source.texcoords ||
            mesh.texcoords.empty() || mesh.texcoords.front() != fixture.first_uv)
            throw std::runtime_error("Furniture material lost its authored second UV stream for " + std::string(fixture.model));
    }
}

void check_bells_art(const std::filesystem::path& romfs) {
    const native_scene::GameLayout bell(romfs, "LBellCounterRT");
    for (const std::string_view pane : {"P_Icon_00", "P_IconBase_00", "W_BaseL_00", "W_BaseStripe_00"}) {
        const auto art = bell.art(pane, native_scene::GameLayoutArt::bell);
        const uint32_t edge = pane.starts_with("P_") ? 96 : 128;
        if (art.width != edge || art.height != edge || art.rgba.size() != size_t(edge) * edge * 4)
            throw std::runtime_error("wrong authored Bells artwork dimensions");
        bool transparent = false, covered = false;
        const std::array<uint8_t, 3> display_color = pane == "W_BaseStripe_00" ?
            std::array<uint8_t, 3>{189, 166, 71} : std::array<uint8_t, 3>{255, 249, 227};
        for (size_t i = 3; i < art.rgba.size(); i += 4) {
            transparent |= art.rgba[i] == 0;
            covered |= art.rgba[i] == 255;
            if (pane != "P_Icon_00" && art.rgba[i] == 255 &&
                !std::ranges::equal(display_color, std::span(art.rgba).subspan(i - 3, 3)))
                throw std::runtime_error("Bells mask tint does not match the displayed stock color");
        }
        if (!transparent || !covered) throw std::runtime_error("missing Bells artwork coverage");
    }
    const auto font = native_scene::read_bell_number_font(romfs);
    if (font.size() < 12 || !std::ranges::equal(std::array<uint8_t, 4>{0, 1, 0, 0}, std::span(font).first(4)))
        throw std::runtime_error("missing original scalable Bells digit font");
}

void check_clothing_display_opacity(const std::filesystem::path& romfs) {
    using namespace native_scene;
    struct Fixture {
        std::string_view model, shape, material, maps;
        uint64_t color, opacity;
    };
    constexpr Fixture cases[]{
        {"FurnitureTopsTopYshirtsH", "Body__mTops", "mTops", "TopsTexTopYshirtsHMadras0",
         0x184f97a84f333175, 0xf5355c68b59f5eb9},
        {"FurnitureBottomsPantsHot", "Body__mBottoms", "mBottoms", "BottomsTexPantsHotDenim4",
         0xc36f5deb585b0e62, 0xea3db5f2f40db3a},
    };
    GameWorldAssets sources(romfs);
    for (const auto& [model, shape, material, maps, color, opacity] : cases) {
        const GameAssetArchive archive(romfs, model);
        const std::array opened{std::string(maps)};
        const auto display = archive.clothing_display(material, 1, color, opacity, opened);
        if (!display || display->texture_archive != maps || display->scene.meshes.size() != 1)
            throw std::runtime_error("Missing original separate-opacity clothing display");
        const auto sample = [&](std::string_view suffix) {
            WorldMeshRecipe recipe{.archive = std::string(model), .model = std::string(model),
                .shape = std::string(shape), .material{.color = WorldTextureSource{
                    std::string(maps), std::string(material).append(suffix)}}};
            return sources.decode(recipe).textures.at(0);
        };
        const auto albedo = sample("_Alb"), mask = sample("_OP");
        const auto expected = pack_garment_opacity(albedo, mask);
        const auto& mesh = display->scene.meshes.front();
        const auto& actual = display->scene.textures.at(mesh.texture.value());
        if (mesh.alpha_cutoff != .5f || actual != expected || actual == apply_opacity(albedo, mask))
            throw std::runtime_error("Clothing display albedo alpha affected independently masked RGB");
    }
}

void check_clothing_display_mips(const std::filesystem::path& romfs) {
    using namespace native_scene;
    const auto verify = [](const std::optional<ClothingDisplay>& display, std::string_view archive,
                           size_t meshes, uint32_t width, size_t mips, bool clamp,
                           std::optional<float> cutoff) {
        if (!display || display->texture_archive != archive || display->scene.meshes.size() != meshes)
            throw std::runtime_error("Missing original clothing display " + std::string(archive));
        const auto& mesh = display->scene.meshes.front();
        const auto& texture = display->scene.textures.at(mesh.texture.value());
        if (mesh.alpha_cutoff != cutoff || texture.width != width || texture.height != 256 ||
            texture.lower_mips.size() != mips || !valid_texture_mips(texture) ||
            texture.clamp != clamp || !texture.anisotropic_4x)
            throw std::runtime_error("Incorrect original clothing display sampler " + std::string(archive));
    };

    const std::array opened{std::string("SocksTexFolded0")};
    const GameAssetArchive socks(romfs, "FtrHangerSocks");
    const GameAssetArchive cap(romfs, "CapHatDenim2");
    verify(socks.clothing_display("mSocks", 3, 0xfce4d0298ebf070c, 0, opened),
           opened[0], 2, 128, 3, false, .5f);
    verify(cap.clothing_display("mCap", 1, 0xf52c1de84ff1a4c1, 0, {}),
           "CapHatDenim2", 1, 256, 8, true, std::nullopt);
}

void check_actor_cap_visibility(const std::filesystem::path& romfs) {
    using native_scene::ActorAssetKind;
    struct Fixture {
        const char* archive;
        const char* shape;
        const char* albedo;
        uint32_t bones, ordinal, joints;
    };
    constexpr Fixture fixtures[]{
        {"NpcSpSza", "Hair_High__mCapVis", "mBody_Alb", 49, 4, 35},
        {"NpcSpTkk", "model__mCapVis", "mBody_Alb", 49, 1, 37},
        {"NpcSpTtlB", "Cap__mCapVis", "mCap_Alb", 38, 3, 30},
        {"NpcNmlAnt00", "Body__mCapVis", "mBody_Alb", 44, 1, 31},
        {"NpcNmlBrd20", "Body__mCapVis", "mCapVis_Alb", 46, 1, 27},
    };
    for (const auto& fixture : fixtures) {
        const native_scene::GameAssetArchive archive(romfs, fixture.archive);
        const auto part = archive.actor_section({ActorAssetKind::body, fixture.bones, fixture.ordinal});
        if (!part || part->material != "mCapVis" || part->albedo != fixture.albedo ||
            part->texture_archive != fixture.archive || part->model.attachment != -1 ||
            part->model.scene.meshes.size() != 1 || part->model.scene.textures.size() != 1 ||
            part->model.bindings.size() != fixture.joints)
            throw std::runtime_error("Missing authored visible head section for " + std::string(fixture.archive));
        const auto authored = archive.mesh(fixture.archive, fixture.shape, true);
        const auto& mesh = part->model.scene.meshes.front();
        if (mesh.positions != authored.positions || mesh.indices != authored.indices || mesh.texcoords != authored.texcoords ||
            mesh.joint_count != fixture.joints || mesh.skin.size() != mesh.positions.size() ||
            mesh.alpha_cutoff || mesh.alpha_blend || mesh.soft_depth || mesh.texture != 0u)
            throw std::runtime_error("Visible head section lost its opaque geometry or skin for " + std::string(fixture.archive));
        if (std::string_view(fixture.archive) != "NpcSpSza") continue;
        std::array<bool, 49> used{};
        for (const auto& influence : mesh.skin)
            for (size_t joint = 0; joint < influence.joints.size(); ++joint)
                if (influence.weights[joint])
                    used.at(part->model.bindings.at(influence.joints[joint]).bone) = true;
        if (mesh.positions.size() != 430 || mesh.indices.size() != 2316 ||
            std::ranges::count(used, true) != 4 || !used[19] || !used[27] || !used[28] || !used[30])
            throw std::runtime_error("Isabelle's bun lost its Head and three authored Hair joint bindings");
    }

    const native_scene::GameAssetArchive isabelle(romfs, "NpcSpSza");
    const auto tie = isabelle.actor_section({ActorAssetKind::body, 49, 3});
    const auto eyes = isabelle.actor_section({ActorAssetKind::body, 49, 1, 0x481a0});
    if (!tie || tie->material != "mCap" || tie->albedo != "mCap_Alb" ||
        !eyes || eyes->material != "mEye" || eyes->albedo == "mEye_Alb.0")
        throw std::runtime_error("Visible NPC hair changed the cap accessory or live expression");
    if (isabelle.actor_section({ActorAssetKind::outfit, 49, 4, 0x481a0}) ||
        isabelle.actor_section({ActorAssetKind::attachment, 49, 4}) ||
        isabelle.actor_section({ActorAssetKind::body, 49, 4, 0x481a0}) ||
        isabelle.actor_section({ActorAssetKind::body, 48, 4}) ||
        isabelle.actor_section({ActorAssetKind::body, 49, 5}))
        throw std::runtime_error("Visible NPC hair admitted a wrong role, expression, skeleton or shape");
    const auto eye_variants = isabelle.actor_expression_bindings(49, 1);
    if (eye_variants.size() != 15 ||
        std::ranges::find(eye_variants, std::array<uint64_t, 2>{0x46490, 0}) == eye_variants.end() ||
        !isabelle.actor_expression_bindings(48, 1).empty() || !isabelle.actor_expression_bindings(49, 4).empty())
        throw std::runtime_error("NPC prefetch lost the exact expression or admitted a non-expression section");
    for (const auto& [color, opacity] : eye_variants)
        if (opacity || !isabelle.actor_section({ActorAssetKind::body, 49, 1, color, opacity}))
            throw std::runtime_error("NPC prefetch produced an unresolvable eye registration");
    for (const auto& [shape, variant] : {std::pair{0u, uint64_t{0}}, std::pair{1u, uint64_t{0x46490}},
                                        std::pair{4u, uint64_t{0}}}) {
        const auto rgba = isabelle.actor_section({ActorAssetKind::body, 49, shape, variant});
        const auto packed = isabelle.actor_section({.kind = ActorAssetKind::body, .bones = 49, .shape = shape,
                                                    .color_binding = variant, .block_albedo = true});
        if (!rgba || !packed || rgba->albedo != packed->albedo ||
            !std::ranges::equal(rgba->model.bindings, packed->model.bindings,
                               [](const auto& a, const auto& b) { return a.bone == b.bone && a.inverse == b.inverse; }) ||
            rgba->model.scene.meshes[0].skin != packed->model.scene.meshes[0].skin)
            throw std::runtime_error("Packed actor albedo changed the authored texture or skin selection");
        const auto& original = rgba->model.scene.textures.at(0);
        const auto& image = packed->model.scene.textures.at(0);
        if (original.bc7 || !image.bc7 || image.srgb || !image.clamp || !image.anisotropic_4x ||
            image.width != original.width || image.height != original.height ||
            image.rgba.size() != native_scene::texture_payload_bytes(image) || !native_scene::valid_texture_mips(image) ||
            image.lower_mips.size() + 1 != std::bit_width(std::max(image.width, image.height)) ||
            native_scene::texture_storage_bytes(image) >= original.rgba.size())
            throw std::runtime_error("Packed actor albedo lost the complete authored BC7 mip chain");
    }
}

void check_park_villager_outfits(const std::filesystem::path& romfs) {
    using namespace native_scene;
    struct Fixture {
        const char* model;
        const char* maps;
        uint32_t bones;
        float edge_specular_intensity;
        uint64_t albedo, opacity;
    };
    constexpr Fixture fixtures[]{
        {"NpcNmlTopsCatOnepieceN", "TopsTexOnepieceBoxNRetro0", 18, .1f, 0x59efe667343cf9a4ull, 0x96c32e09921f7e98ull},
        {"NpcNmlTopsPbrTshirtsL", "TopsTexTopOuterLFlight1", 15, .05f, 0x22f20e7b210085c2ull, 0x4f5b7644778f8a52ull},
        {"NpcNmlTopsShpTshirtsL", "TopsTexTopOuterLFlowerknit0", 22, .1f, 0xec838e5078d710acull, 0x17e2c7078ffe0affull},
    };
    const std::array<std::string, 3> opened{fixtures[2].maps, fixtures[0].maps, fixtures[1].maps};
    for (const auto& fixture : fixtures) {
        const GameAssetArchive archive(romfs, fixture.model);
        ActorAssetRequest request{ActorAssetKind::outfit, fixture.bones, 0, fixture.albedo, fixture.opacity, opened};
        const auto original = archive.actor_section(request);
        request.park_surfaces = true;
        const auto mapped = archive.actor_section(request);
        if (!original || !mapped || original->texture_archive != fixture.maps || mapped->texture_archive != fixture.maps ||
            mapped->material != "mTops" || mapped->albedo != "mTops_Alb" ||
            original->model.scene.meshes.size() != 1 || mapped->model.scene.meshes.size() != 1 ||
            original->model.attachment != mapped->model.attachment ||
            !std::ranges::equal(original->model.bindings, mapped->model.bindings, [](const auto& a, const auto& b) {
                return a.bone == b.bone && a.inverse == b.inverse;
            }))
            throw std::runtime_error(std::string("Park villager outfit changed the authored assembly for ") + fixture.model);
        const auto& base = original->model.scene.meshes.front();
        const auto& mesh = mapped->model.scene.meshes.front();
        const auto& textures = mapped->model.scene.textures;
        if (!mesh.texture || !base.texture || base.park_surface || mesh.positions != base.positions ||
            mesh.texcoords != base.texcoords || mesh.indices != base.indices || mesh.skin != base.skin ||
            mesh.joint_count != base.joint_count || mesh.alpha_cutoff != .5f || mesh.alpha_cutoff != base.alpha_cutoff ||
            mesh.alpha_blend || mesh.front_faces_only ||
            textures.at(*mesh.texture) != original->model.scene.textures.at(*base.texture))
            throw std::runtime_error(std::string("Park villager outfit changed the fallback draw for ") + fixture.model);
        if (!mesh.park_surface || !mesh.park_surface->equipment || !mesh.park_surface->opacity ||
            mesh.park_surface->equipment->profile != ParkEquipmentProfile::masked_wearable ||
            mesh.surface_normals.size() != mesh.positions.size() || mesh.surface_tangents.size() != mesh.positions.size())
            throw std::runtime_error(std::string("Park villager outfit profile rejected ") + fixture.model);

        const auto& surface = *mesh.park_surface;
        const auto& albedo = textures.at(surface.albedo);
        const auto& normal = textures.at(surface.normal);
        const auto& mix = textures.at(surface.mix);
        const auto& opacity = textures.at(*surface.opacity);
        if (!albedo.bc7 || !albedo.srgb || !normal.bc5_signed || !mix.bc7 || mix.srgb || opacity.srgb ||
            texture_block_bytes(opacity) || albedo.width != 320 || opacity.width != 256 ||
            surface.equipment->edge_specular_intensity != fixture.edge_specular_intensity)
            throw std::runtime_error("Park villager outfit lost the selected original maps");
        for (const auto* map : {&albedo, &normal, &mix, &opacity})
            if (!map->clamp || !map->anisotropic_4x || map->lower_mips.size() != 8 || !valid_texture_mips(*map))
                throw std::runtime_error("Park villager outfit lost an authored mip chain");
    }

    const GameAssetArchive cat(romfs, fixtures[0].model);
    if (cat.actor_section({ActorAssetKind::outfit, fixtures[0].bones, 0, fixtures[0].albedo,
                           fixtures[1].opacity, opened, false, true}) ||
        cat.actor_section({ActorAssetKind::outfit, fixtures[0].bones, 255, fixtures[0].albedo,
                           fixtures[0].opacity, opened, false, true}))
        throw std::runtime_error("Park villager outfit used the wrong evaluated shape or texture pairing");
}

void check_park_actor_attachments(const std::filesystem::path& romfs) {
    using namespace native_scene;
    using Profile = ParkEquipmentProfile;
    struct Fixture {
        const char* archive;
        uint32_t bones, shape;
        int attachment;
        std::optional<Profile> profile;
        uint64_t binding{};
        std::string_view variant{};
    };
    constexpr Fixture fixtures[]{
        {"ToolCanTea", 2, 0, 1, Profile::opaque_tool},
        {"ToolBagFruit", 2, 0, 1, Profile::opaque_tool},
        {"ToolBagHigh", 4, 0, -1, Profile::opaque_wearable},
        {"ToolDumbbellLight", 2, 0, 1, Profile::opaque_wearable},
        {"ToolBroomBamboo", 5, 0, -1, Profile::opaque_tool},
        {"AccessoryGlassKpp", 1, 0, 0, Profile::opaque_tool},
        {"ToolWateringFirst", 2, 0, 1, Profile::opaque_tool, 0xb563f1440d0d4e75ull, "ToolWateringFirstReBody0"},
        {"ToolWateringFirst", 2, 0, 1, Profile::opaque_tool, 0x52a6f298e5178b5full, "ToolWateringFirstReBody1"},
        {"ToolGuiterTkk", 1, 0, 0, std::nullopt},
        {"ToolGuiterTkk", 1, 1, 0, std::nullopt},
    };
    std::optional<Texture> first_remake;
    for (const auto& fixture : fixtures) {
        const GameAssetArchive archive(romfs, fixture.archive);
        ActorAssetRequest request{.kind = ActorAssetKind::attachment, .bones = fixture.bones,
                                  .shape = fixture.shape, .color_binding = fixture.binding};
        const auto original = archive.actor_section(request);
        request.park_surfaces = true;
        const auto mapped = archive.actor_section(request);
        const std::string_view variant = fixture.variant.empty() ? fixture.archive : fixture.variant;
        if (!original || !mapped || mapped->texture_archive != variant || original->texture_archive != variant ||
            original->model.attachment != fixture.attachment || mapped->model.attachment != fixture.attachment ||
            original->model.scene.meshes.size() != 1 || mapped->model.scene.meshes.size() != 1 ||
            !std::ranges::equal(original->model.bindings, mapped->model.bindings, [](const auto& a, const auto& b) {
                return a.bone == b.bone && a.inverse == b.inverse;
            }))
            throw std::runtime_error(std::string("Park actor attachment changed the assembly for ") + fixture.archive);

        const auto& base = original->model.scene.meshes.front();
        const auto& mesh = mapped->model.scene.meshes.front();
        const auto& textures = mapped->model.scene.textures;
        if (!base.texture || !mesh.texture || base.park_surface || mesh.positions != base.positions ||
            mesh.indices != base.indices || mesh.texcoords != base.texcoords || mesh.skin != base.skin ||
            mesh.joint_count != base.joint_count || mesh.alpha_cutoff != base.alpha_cutoff ||
            mesh.alpha_blend != base.alpha_blend || mesh.front_faces_only != base.front_faces_only ||
            textures.at(*mesh.texture) != original->model.scene.textures.at(*base.texture))
            throw std::runtime_error(std::string("Park actor attachment changed the fallback draw for ") + fixture.archive);

        if (!fixture.profile) {
            if (mesh.park_surface || textures != original->model.scene.textures)
                throw std::runtime_error("Park actor attachment admitted an unsupported guitar material");
            continue;
        }
        if (!mesh.park_surface || !mesh.park_surface->equipment || mesh.park_surface->opacity ||
            mesh.park_surface->equipment->profile != *fixture.profile ||
            mesh.surface_normals.size() != mesh.positions.size() || mesh.surface_tangents.size() != mesh.positions.size())
            throw std::runtime_error(std::string("Park actor attachment profile rejected ") + fixture.archive);

        const auto& surface = *mesh.park_surface;
        const auto& albedo = textures.at(surface.albedo);
        const auto& normal = textures.at(surface.normal);
        const auto& mix = textures.at(surface.mix);
        const bool wearable = *fixture.profile == Profile::opaque_wearable;
        if (surface.roughness_channel != (wearable ? 3u : 2u) || surface.dielectric_f0 != (wearable ? .01f : .04f) ||
            !albedo.srgb || !normal.bc5_signed || mix.srgb ||
            (wearable ? (!albedo.bc7 || !mix.bc7) : (!albedo.bc1 || !mix.bc1)))
            throw std::runtime_error(std::string("Park actor attachment lost its authored maps for ") + fixture.archive);
        for (const auto* map : {&albedo, &normal, &mix})
            if (!map->clamp || !map->anisotropic_4x || !valid_texture_mips(*map) ||
                map->lower_mips.size() + 1 != std::bit_width(std::max(map->width, map->height)))
                throw std::runtime_error("Park actor attachment lost its authored sampler or mip chain");
        if (fixture.binding) {
            if (first_remake && *first_remake == albedo)
                throw std::runtime_error("Park actor attachment lost the selected original recolor");
            first_remake = albedo;
        }
    }
}

void check_actor_mix_alpha(const std::filesystem::path& romfs) {
    using native_scene::ActorAssetKind;
    const native_scene::GameAssetArchive archive(romfs, "NpcSpGstB");
    const auto back = archive.actor_section({ActorAssetKind::body, 34, 0});
    if (!back || back->material != "mBodyBack" || back->model.scene.meshes.size() != 1 ||
        back->model.scene.meshes.front().alpha_cutoff || back->model.scene.meshes.front().alpha_blend)
        throw std::runtime_error("Wisp lost its opaque body back");

    struct Fixture {
        uint32_t shape;
        uint64_t albedo_offset, mix_offset;
        std::string_view albedo;
        std::array<uint32_t, 2> sample_position;
        std::array<uint8_t, 4> sample;
        size_t visible_texels;
    };
    constexpr Fixture fixtures[]{
        {2, 0, 0, "mEye_Alb.0", {78, 22}, {152, 156, 158, 255}, 2329},
        {2, 0x1d7e8, 0x20668, "mEye_Alb.1", {78, 22}, {152, 157, 158, 0}, 1398},
        {2, 0x1d500, 0x20668, "mEye_Alb.0", {78, 22}, {152, 156, 158, 0}, 1398},
        {2, 0x1d7e8, 0x20380, "mEye_Alb.1", {78, 22}, {152, 157, 158, 255}, 2329},
        {3, 0, 0, "mMouth_Alb.0", {71, 15}, {158, 188, 194, 0}, 7314},
        {3, 0x26368, 0x27d90, "mMouth_Alb.1", {71, 15}, {158, 188, 194, 255}, 8294},
        {3, 0x26080, 0x27d90, "mMouth_Alb.0", {71, 15}, {158, 188, 194, 255}, 8294},
        {3, 0x26368, 0x27aa8, "mMouth_Alb.1", {71, 15}, {158, 188, 194, 0}, 7314},
    };
    for (const auto& fixture : fixtures) {
        const auto face = archive.actor_section({ActorAssetKind::body, 34, fixture.shape,
                                                  fixture.albedo_offset, fixture.mix_offset});
        const auto name = std::string(fixture.albedo);
        if (!face || face->albedo != fixture.albedo || face->model.scene.meshes.size() != 1 ||
            face->model.scene.textures.size() != 1)
            throw std::runtime_error("Wisp lost its evaluated expression " + name);
        const auto& mesh = face->model.scene.meshes.front();
        if (!mesh.front_faces_only || mesh.alpha_blend || mesh.alpha_cutoff != 0.5f || mesh.joint_count != 1 ||
            !native_scene::valid_vertex_coverage(mesh))
            throw std::runtime_error("Wisp lost its authored face cutoff, winding or skin for " + name);
        const auto& pixels = face->model.scene.textures.front();
        const auto [x, y] = fixture.sample_position;
        if (!pixels.clamp || pixels.width != 256 || pixels.height != 128 ||
            pixels.rgba.size() != native_scene::texture_payload_bytes(pixels) ||
            !std::ranges::equal(fixture.sample, std::span(pixels.rgba).subspan(4 * (size_t{y} * pixels.width + x), 4)))
            throw std::runtime_error("Wisp lost the authored albedo and Mix alpha for " + name);
        size_t visible_texels = 0;
        for (size_t i = 3; i < pixels.rgba.size(); i += 4) visible_texels += pixels.rgba[i] >= 128;
        if (visible_texels != fixture.visible_texels)
            throw std::runtime_error("Wisp's selected Mix alpha yields a different cutout for " + name);
    }
    if (archive.actor_section({ActorAssetKind::body, 34, 2, 0x1d7e8, 0}) ||
        archive.actor_section({ActorAssetKind::body, 34, 2, 0x1d7e8, 0x27d90}))
        throw std::runtime_error("Wisp admitted a missing or wrong-material Mix binding");
    const auto eye_variants = archive.actor_expression_bindings(34, 2);
    if (std::ranges::find(eye_variants, std::array<uint64_t, 2>{0x1d7e8, 0x20668}) == eye_variants.end())
        throw std::runtime_error("NPC prefetch lost the authored expression opacity pairing");
    const auto composed = archive.actor_section({.kind = ActorAssetKind::body, .bones = 34, .shape = 2,
        .color_binding = 0x1d7e8, .opacity_binding = 0x20668, .block_albedo = true});
    if (!composed || composed->model.scene.textures.at(0).bc7)
        throw std::runtime_error("Packed actor albedo skipped the authored Mix alpha composition");
    for (const auto& [color, opacity] : eye_variants)
        if (!opacity || !archive.actor_section({ActorAssetKind::body, 34, 2, color, opacity}))
            throw std::runtime_error("NPC prefetch produced an unresolvable Mix-alpha registration");
}

void check_house_entrance(const std::filesystem::path& romfs) {
    const native_scene::GameAssetArchive wall(romfs, "HouseWallPA00StandardA");
    const auto exterior = wall.house_exterior("HouseWallPA00StandardA", 1, 0);
    if (exterior.meshes.size() != 2 || exterior.meshes.front().soft_depth)
        throw std::runtime_error("The resident house wall lost its authored entrance section");
    const auto& panel = exterior.meshes.back();
    if (panel.positions.size() != 8 || panel.indices.size() != 18 || !panel.soft_depth ||
        panel.soft_depth->fade_range != 4.f || !panel.alpha_blend || panel.joint_count ||
        panel.texcoords.size() != panel.positions.size())
        throw std::runtime_error("The entrance lost its rigid geometry or authored depth fade");
    constexpr std::array ramp{204.f / 255.f, 1.f, 77.f / 255.f, 0.f};
    for (std::size_t pair = 0; pair < ramp.size(); ++pair)
        if (panel.texcoords[2 * pair][0] != ramp[pair] || panel.texcoords[2 * pair + 1][0] != ramp[pair])
            throw std::runtime_error("The entrance lost its perspective-interpolated vertex red");
}

void check_stucco_house_wall(const std::filesystem::path& romfs) {
    constexpr std::string_view model = "HouseWallNAStuccoA";
    const native_scene::GameAssetArchive wall(romfs, model);
    const auto exterior = wall.house_exterior(model, 1, 0);
    if (exterior.meshes.size() != 5 || exterior.textures.size() != 5 ||
        exterior.textures[0].width != 1024 || exterior.textures[0].height != 1024)
        throw std::runtime_error("The stucco wall lost its authored wall material");

    struct Section { std::string_view shape; std::size_t triangles; };
    constexpr Section sections[]{{"DoorFrame__mWallA", 891}, {"Wall_1__mWallA", 318}};
    for (std::size_t i = 0; i < std::size(sections); ++i) {
        const auto& section = sections[i];
        const auto authored = wall.mesh(model, section.shape, true);
        const auto& mesh = exterior.meshes[i];
        if (mesh.indices.size() != section.triangles * 3 || mesh.indices != authored.indices ||
            mesh.positions != authored.positions || mesh.texcoords != authored.texcoords ||
            mesh.texture != 0 || mesh.alpha_blend || mesh.alpha_cutoff || mesh.joint_count)
            throw std::runtime_error("The stucco wall lost its opaque authored geometry for " + std::string(section.shape));
    }
    struct Fixture {
        std::string_view shape;
        std::size_t triangles, texel;
        std::array<uint8_t, 4> color;
    };
    constexpr Fixture fixtures[]{
        {"Board__mSignboard", 56, 87, {115, 97, 74, 255}},
        {"Lamp_parts1__mLamp", 562, 8, {41, 40, 41, 255}},
    };
    for (std::size_t i = 0; i < std::size(fixtures); ++i) {
        const auto& fixture = fixtures[i];
        const auto authored = wall.mesh(model, fixture.shape, true);
        const auto& mesh = exterior.meshes[2 + i];
        if (mesh.indices.size() != fixture.triangles * 3 || mesh.indices != authored.indices ||
            mesh.positions != authored.positions || mesh.texcoords != authored.texcoords ||
            mesh.texture != 1 + i || mesh.alpha_blend || mesh.alpha_cutoff || mesh.joint_count)
            throw std::runtime_error("The stucco wall lost its original porch fixture " + std::string(fixture.shape));
        const auto& texture = exterior.textures.at(*mesh.texture);
        if (texture.width != 128 || texture.height != 128 ||
            !std::ranges::equal(fixture.color, std::span(texture.rgba).subspan(fixture.texel * 4, 4)))
            throw std::runtime_error("The stucco wall lost its authored porch fixture albedo");
    }
    const auto& lamp = exterior.meshes[3].surface_emission;
    if (exterior.meshes[2].surface_emission || !lamp || lamp->shape != 5 || lamp->texture != 3 ||
        lamp->intensity != 0.f || !lamp->fog_ignore || lamp->edge || lamp->uv_transform != std::array{1.f, 1.f, 0.f, 0.f})
        throw std::runtime_error("The porch lamp lost its evaluated emission binding or daytime default");
    const auto& glow = exterior.textures.at(lamp->texture);
    constexpr std::array<uint8_t, 4> amber{173, 125, 41, 255};
    if (!glow.srgb || glow.width != 128 || glow.height != 128 ||
        !std::ranges::equal(amber, std::span(glow.rgba).subspan(68 * 4, 4)))
        throw std::runtime_error("The porch lamp lost its authored amber emission map");
    const auto& entrance = exterior.meshes.back();
    if (!entrance.soft_depth || !entrance.soft_depth->house_entrance || !entrance.alpha_blend ||
        entrance.indices != wall.mesh(model, "Door_Dark__mSoftMesh", false).indices || entrance.joint_count)
        throw std::runtime_error("The stucco wall lost its authored entrance section");
}

void check_tiled_house_roof(const std::filesystem::path& romfs) {
    constexpr std::string_view model = "HouseRoofNATileC";
    const native_scene::GameAssetArchive roof(romfs, model);
    const auto exterior = roof.house_exterior(model, 1, 0);
    constexpr std::array<std::string_view, 2> shapes{"ChimneyBase__mRoofA", "RoofTop__mRoofA"};
    constexpr std::array<std::size_t, 2> triangles{1841, 366};
    if (exterior.meshes.size() != shapes.size() || exterior.textures.size() != 1)
        throw std::runtime_error("The tiled roof lost its authored roof material");
    for (std::size_t i = 0; i < shapes.size(); ++i) {
        const auto authored = roof.mesh(model, shapes[i], true);
        const auto& mesh = exterior.meshes[i];
        if (mesh.indices.size() != triangles[i] * 3 || mesh.indices != authored.indices ||
            mesh.positions != authored.positions || mesh.texcoords != authored.texcoords || mesh.texture != 0 ||
            mesh.alpha_blend || mesh.alpha_cutoff || mesh.joint_count)
            throw std::runtime_error("The tiled roof lost its opaque authored geometry for " + std::string(shapes[i]));
    }
}

void check_house_snow(const std::filesystem::path& romfs) {
    constexpr std::array cases{
        std::pair{"HouseRoofPA00StandardC", "Snow__mWinterSnow"},
        std::pair{"HouseRoofNASlateH", "Snow__mWinterSnow"},
        std::pair{"HouseRoofNAMetalB", "Snow__mWinterSnow"},
        std::pair{"HouseWallPA00StandardA", "Snow3__mWinterSnow"},
    };
    for (const auto& [model, shape] : cases) {
        const native_scene::GameAssetArchive asset(romfs, model);
        const auto snow = asset.house_snow(model);
        const auto authored = asset.mesh(model, shape, true);
        if (snow.meshes.size() != 1 || snow.textures.size() != 1 || snow.textures[0].width != 256 ||
            snow.textures[0].height != 256)
            throw std::runtime_error("Missing authored house snow surface or shared texture");
        const auto& mesh = snow.meshes[0];
        if (mesh.positions != authored.positions || mesh.indices != authored.indices ||
            mesh.texcoords != authored.texcoords || mesh.alpha_cutoff || mesh.alpha_blend ||
            mesh.texture != 0 || !mesh.rigid_wave)
            throw std::runtime_error("House snow lost its original opaque section or wave setting");
    }
}

void check_construction_snow(const std::filesystem::path& romfs) {
    struct Case {
        std::string_view archive, model, shape;
        uint32_t bones, ordinal;
        bool skinned;
    };
    constexpr std::array cases{
        Case{"StrcOfficeA01", "StrcOfficeA01", "Snow19__mWinterSnow", 12, 6, true},
        Case{"StrcHotelA00", "StrcHotelA00", "Roof_Snow__mWinterSnow", 3, 6, false},
        Case{"StrcAirPortA00", "StrcAirPortA00", "SBb1_low2__mWinterSnow", 2, 5, false},
        Case{"BridgeLog", "BridgeLog03", "Snow_Side3__mWinterSnow", 1, 1, false},
        Case{"BridgeBricks", "BridgeBricksDiagonal025", "Snow_Pillar1_1__mWinterSnow", 1, 2, false},
        Case{"BridgeBricks", "BridgeBricksDiagonal025", "Snow_Road1__mWinterSnow", 1, 3, false},
        Case{"BridgeSuspension", "BridgeSuspension03", "pCube16__mWinterSnow", 5, 1, true},
        Case{"SlopeStoneStair", "SlopeStoneStair", "pCube10__mWinterSnow", 1, 1, false},
    };
    for (const auto& [archive, model, shape, bones, ordinal, skinned] : cases) {
        const native_scene::GameAssetArchive asset(romfs, archive);
        const auto snow = asset.field_model(model, bones, {}, {}, 1u << ordinal);
        if (!snow || snow->scene.meshes.size() != 1 || snow->scene.textures.size() != 1 ||
            snow->scene.textures.front().rgba.size() != 4)
            throw std::runtime_error("Missing selected construction snow for " + std::string(model));
        const auto authored = asset.mesh(model, shape, true);
        const auto& mesh = snow->scene.meshes.front();
        if (mesh.positions != authored.positions || mesh.indices != authored.indices ||
            mesh.texcoords != authored.texcoords || mesh.alpha_cutoff || mesh.alpha_blend || !mesh.rigid_wave ||
            (!mesh.skin.empty() != skinned) || (!snow->bindings.empty() != skinned))
            throw std::runtime_error("Construction snow lost its geometry or pose binding for " + std::string(model));
        const auto base = asset.field_model(model, bones, {}, {});
        if (base && std::ranges::any_of(base->scene.meshes, [&](const auto& part) {
                return part.positions == authored.positions && part.indices == authored.indices;
            })) throw std::runtime_error("Construction snow was loaded without live shape selection");
    }
    const native_scene::GameAssetArchive bricks(romfs, "BridgeBricks");
    const auto assembled = bricks.field_model("BridgeBricksDiagonal025", 1, {}, {}, (1u << 2) | (1u << 3));
    if (!assembled || assembled->scene.meshes.size() != 2)
        throw std::runtime_error("The winter bridge lost one of its two visible snow sections");
}

void check_winter_plants(const std::filesystem::path& romfs) {
    constexpr std::array families{
        std::pair{"PltTreeOakSnow", "PltTreeOak4Snow"},
        std::pair{"PltTreeCedarSnow", "PltTreeCedar4Snow"},
        std::pair{"PltTreePalmSnow", "PltTreePalm4Snow"},
        std::pair{"PltTreeBambooSnow", "PltTreeBamboo4Snow"},
        std::pair{"PltTreeCedarDecoSnow", "PltTreeCedarDecoASnow"},
        std::pair{"PltBushAzaleaSnow", "PltBushAzalea2Snow"},
        std::pair{"PltBushCamelliaSnow", "PltBushCamellia4Snow"},
        std::pair{"PltBushHibiscusSnow", "PltBushHibiscus2Snow"},
        std::pair{"PltBushHollySnow", "PltBushHolly4Snow"},
        std::pair{"PltBushHydrangeaSnow", "PltBushHydrangea2Snow"},
        std::pair{"PltBushOsmanthusSnow", "PltBushOsmanthus2Snow"},
        std::pair{"PltBushPlumeriaSnow", "PltBushPlumeria2Snow"},
    };
    for (const auto& [archive, model] : families) {
        const auto plant = native_scene::GameAssetArchive(romfs, archive).winter_plant(model);
        if (plant.meshes.size() < 2 || plant.textures.size() != plant.meshes.size() ||
            !std::ranges::any_of(plant.meshes, [](const auto& mesh) { return mesh.alpha_cutoff == .5f; }) ||
            !std::ranges::any_of(plant.meshes, [&](const auto& mesh) {
                return !mesh.alpha_cutoff && !mesh.alpha_blend && mesh.rigid_wave && mesh.texture &&
                    plant.textures[*mesh.texture].rgba == std::vector<uint8_t>{179, 182, 191, 255};
            })) throw std::runtime_error("Winter plant lost its authored cutout or snow geometry for " + std::string(model));
    }
}

void check_house_curtain(const std::filesystem::path& romfs) {
    constexpr std::string_view model = "HouseWallNAStuccoA";
    const native_scene::GameAssetArchive wall(romfs, model);
    const auto curtain = wall.house_curtain(model, 4);
    if (!curtain || curtain->attachment != -1 || curtain->scene.meshes.size() != 1 ||
        curtain->scene.textures.size() != 1 || wall.house_curtain(model, 3))
        throw std::runtime_error("The house curtain lost its four-bone authored assembly");
    const auto original = wall.mesh(model, "Curtain__mCurtain", true);
    const auto& mesh = curtain->scene.meshes.front();
    if (mesh.indices.size() != 170 * 3 || mesh.indices != original.indices || mesh.positions != original.positions ||
        mesh.texcoords != original.texcoords || mesh.skin.size() != 104 || mesh.texture != 0 || !mesh.rigid_wave ||
        mesh.alpha_blend || mesh.alpha_cutoff || mesh.joint_count != curtain->bindings.size() ||
        curtain->bindings.size() != 3 || curtain->bindings[0].bone != 1 || curtain->bindings[1].bone != 2)
        throw std::runtime_error("The house curtain lost its original UVs, drawable geometry or curtain bones");
    if (std::ranges::count_if(mesh.skin, [&](const auto& influence) {
            return influence.weights[1] && influence.joints[0] != influence.joints[1] &&
                   std::max(influence.joints[0], influence.joints[1]) == 1;
        }) != 92)
        throw std::runtime_error("The house curtain lost the blended weights at its fold");
    const auto& texture = curtain->scene.textures.front();
    if (texture.width != 128 || texture.height != 128)
        throw std::runtime_error("The house curtain lost its original shared fabric texture");
}

void check_house_window(const std::filesystem::path& romfs) {
    constexpr std::string_view model = "HouseDoorWindowAR";
    const native_scene::GameAssetArchive door(romfs, model);
    const auto fallback = door.house_exterior(model, 3, 1);
    const auto hinge = door.house_exterior(model, 3, 1, true);
    const auto knob = door.house_exterior(model, 3, 2);
    if (hinge.meshes.size() != 2 || knob.meshes.size() != 1 || knob.meshes[0].house_window)
        throw std::runtime_error("House window geometry did not attach to the hinge");
    if (hinge.textures != fallback.textures ||
        std::ranges::any_of(hinge.meshes, [](const auto& mesh) { return mesh.park_surface.has_value(); }))
        throw std::runtime_error("Park exterior admission changed the split house door or window materials");
    if (!hinge.meshes.front().rigid_wave || !hinge.meshes.back().rigid_wave || !knob.meshes.front().rigid_wave)
        throw std::runtime_error("Door leaf, glass and knob lost their authored wave setting");
    const auto& glass = hinge.meshes.back();
    if (!glass.house_window || native_scene::surface_emission_shape(glass) != 1 ||
        !glass.texture || glass.indices.size() != 249 || glass.alpha_blend ||
        glass.joint_count || glass.house_window->emission_uv != std::array{1.f, 1.f, 0.f, -.2f} ||
        glass.house_window->controls[1] != 1.f || hinge.textures.at(*glass.texture).srgb)
        throw std::runtime_error("The door window lost its authored opaque pane, Mix map or parallax");
    const auto& mix = hinge.textures.at(*glass.texture);
    if (mix.width != 256 || mix.height != 256 || mix.lower_mips.size() != 8 ||
        !native_scene::valid_texture_mips(mix) || mix.clamp || mix.repeat_v || !mix.clamp_v || !mix.anisotropic_4x)
        throw std::runtime_error("The door window lost its authored Mix mip levels or repeat U/clamp V sampler");
    constexpr std::string_view vertical = "HouseDoorVerticalWindowAR", standard = "HouseDoorStandardHS";
    const auto tall = native_scene::GameAssetArchive(romfs, vertical).house_exterior(vertical, 3, 1);
    const auto solid = native_scene::GameAssetArchive(romfs, standard).house_exterior(standard, 3, 1);
    if (tall.meshes.size() != 2 || !tall.meshes.back().house_window ||
        native_scene::surface_emission_shape(tall.meshes.back()) != 1 || solid.meshes.size() != 1 ||
        solid.meshes.front().house_window || native_scene::surface_emission_shape(solid.meshes.front()) != UINT32_MAX)
        throw std::runtime_error("Window admission did not follow the authored door style");
}

void check_fence_snow(const std::filesystem::path& romfs) {
    constexpr std::array families{
        std::pair{"FenceWoodWhite", "FenceWoodWhite"},
        std::pair{"FenceHorizontalWood", "FenceHorizontalWood"},
        std::pair{"FenceIkegakiSnow", "FenceIkegaki"},
    };
    for (const auto& [archive, base] : families) {
        const native_scene::GameAssetArchive source(romfs, archive);
        for (const char form : std::string_view{"ABCDGH"}) {
            const auto model = std::string(base) + '_' + form;
            const auto scene = source.fence_snow(model);
            if (scene.meshes.size() != 1 || scene.textures.size() != 1)
                throw std::runtime_error("Missing authored fence snow for " + model);
            const auto& mesh = scene.meshes.front();
            const auto& color = scene.textures.front();
            if (!mesh.rigid_wave || !mesh.texture || mesh.alpha_blend || mesh.alpha_cutoff ||
                mesh.positions.size() < 20 || mesh.indices.size() < 60 ||
                !std::ranges::any_of(mesh.positions, [](const auto& p) { return p[1] > 5.f; }) ||
                color.rgba != std::vector<uint8_t>{144, 151, 165, 255})
                throw std::runtime_error("Fence snow lost its authored cap geometry or pigment for " + model);
        }
    }
}

void check_park_clouds(const std::filesystem::path& romfs) {
    using namespace native_scene;
    const auto asset = GameAssetArchive(romfs, "CloudVR").park_clouds();
    constexpr std::array<uint64_t, 4> fingerprints{
        0xeee18969e178d663ull, 0x8430c01b34dc7325ull, 0xcbadbb382cc8ac72ull, 0x72ebcf2f7d3873efull};
    if (asset.fingerprints != fingerprints || asset.textures[0].lower_mips.size() != 8 ||
        !std::ranges::all_of(asset.textures, [](const auto& t) { return !t.srgb && valid_texture_mips(t); }))
        throw std::runtime_error("CloudVR lost its authored texture sources or mip levels");
    const std::vector<uint64_t> weather_fingerprints{0x271eee1ddefb59b8ull, 0x6f3b65b99e6fc662ull,
        0xb0258d04623155eeull, 0xe08d013c734db0dbull, 0x98983dca44b5958bull};
    if (asset.weather_seed_fingerprints != weather_fingerprints || asset.weather_seeds.size() != weather_fingerprints.size())
        throw std::runtime_error("CloudVR lost its authored weather seed identities");
    for (size_t i = 0; i < asset.weather_seeds.size(); ++i) {
        const auto& texture = asset.weather_seeds[i];
        const bool rgba = i == 3;
        if (texture.srgb || !valid_texture_mips(texture) || texture.width != (rgba ? 384u : 256u) ||
            texture.height != (rgba ? 128u : 256u) || texture.lower_mips.size() != (rgba ? 0u : 8u))
            throw std::runtime_error("CloudVR lost its authored weather texture dimensions or mip chain");
        bool swizzled = true;
        for (size_t pixel = 0; pixel < texture.rgba.size(); pixel += 4)
            swizzled &= texture.rgba[pixel] == texture.rgba[pixel + 1] && texture.rgba[pixel] == texture.rgba[pixel + 2];
        if (swizzled == rgba)
            throw std::runtime_error("CloudVR changed the authored weather channel mapping");
    }
    ParkCloudState cloud{.fingerprints = fingerprints};
    const auto seed = [&] { return park_cloud_seed_index(cloud, asset.fingerprints, asset.weather_seed_fingerprints); };
    if (seed() != 0u) throw std::runtime_error("CloudVR lost its original weather seed");
    cloud.fingerprints[park_cloud_weather_slot] = weather_fingerprints[1];
    if (seed() != 2u) throw std::runtime_error("CloudVR failed to select the Cirrostratus seed");
    cloud.fingerprints[park_cloud_weather_slot] = 1;
    if (seed()) throw std::runtime_error("CloudVR selected an unknown weather seed");
    cloud.fingerprints[park_cloud_weather_slot] = weather_fingerprints[1];
    cloud.fingerprints[0] = 1;
    if (seed()) throw std::runtime_error("CloudVR selected a weather seed with an unrelated texture change");
    if (asset.clamp_v[0] != ParkCloudWrapV{false, false, true, false} ||
        asset.clamp_v[1] != ParkCloudWrapV{false, true, true, false})
        throw std::runtime_error("CloudVR lost its authored seasonal sampler wrapping");
    for (const auto& geometry : asset.geometry)
        if (geometry.indices.size() != 2088 || geometry.vertices.size() != 410)
            throw std::runtime_error("CloudVR lost its authored meshes");
    const auto& winter = asset.geometry[0].vertices[0];
    const auto& summer = asset.geometry[1].vertices[0];
    if (winter.position != summer.position || winter.uv0 != summer.uv0 || winter.uv1 == summer.uv1)
        throw std::runtime_error("CloudVR lost its seasonal second UV stream");
}

void check_vr_moon(const std::filesystem::path& romfs) {
    using namespace native_scene;
    const auto moon = GameAssetArchive(romfs, vr_moon_model).vr_moon();
    if (moon.mesh.positions.size() != 4 || moon.mesh.indices.size() != 6 || moon.mesh.texcoords.size() != 4 ||
        moon.texture_keys[0] != 0xcdfb94009f692713ull || moon.texture_keys[1] != 0x52e934d13bccb702ull ||
        moon.texture_keys[2] != 0xaab6d53fabf0b8d4ull || moon.texture_keys[3] != 0x85dc4bdb594b6d27ull ||
        moon.texture_keys[18] != 0xa9131159f62ea7dbull || moon.texture_keys.back() != 0x9449bb5caf5026c8ull ||
        !std::ranges::all_of(moon.textures, [](const auto& texture) {
            return valid_texture_mips(texture) && texture.lower_mips.size() == 8;
        }))
        throw std::runtime_error("VRMoon lost its authored mesh, texture bindings or phase mip levels");
}

void check_door_ornaments(const std::filesystem::path& romfs) {
    using native_scene::GameAssetArchive;
    constexpr std::string_view festive = "FtrDoorOrnamentXmasWreath";
    constexpr std::string_view baubles = "FtrDoorOrnamentWreathOrnament";
    const GameAssetArchive wreath_archive(romfs, festive), ornament_archive(romfs, baubles);
    const auto wreath = wreath_archive.furniture(festive, 1, {}, {});
    const auto ornament = ornament_archive.furniture(baubles, 1, {"FtrDoorOrnamentWreathOrnamentReBody0"}, {});
    if (!wreath || wreath->scene.meshes.size() != 2 || !ornament || ornament->scene.meshes.size() != 1)
        throw std::runtime_error("Missing original door ornament sections");
    const auto matches = [](const auto& mesh, const auto& original, float cutoff, bool front_only) {
        return mesh.positions == original.positions && mesh.indices == original.indices &&
               mesh.texcoords == original.texcoords && mesh.rigid_wave && mesh.texture &&
               !mesh.alpha_blend && mesh.alpha_cutoff == cutoff && mesh.front_faces_only == front_only &&
               native_scene::valid_vertex_coverage(mesh);
    };
    if (!matches(wreath->scene.meshes[0], wreath_archive.mesh(festive, "A_low__mBody", true), 0.f, true) ||
        !matches(wreath->scene.meshes[1], wreath_archive.mesh(festive, "BlueBall_low11__mLeaf", true), 0.5f, false) ||
        !matches(ornament->scene.meshes.front(), ornament_archive.mesh(baubles, "Bone__mReBody", true), 0.f, true))
        throw std::runtime_error("Door ornaments lost their authored geometry, UVs, wave or face and cutout states");
    constexpr uint64_t wreath_opacity[]{
        0x6b5989e3c5bb4bd6ull, 0xf619eaae345298feull, 0x55243469a0c1dfe9ull, 0x64364976bb4bcfb0ull,
        0xdf7e3c6a26e79475ull, 0xf0f942bb8d1fb1b9ull, 0x656e44c4975fe318ull, 0xaf63da4c8601e926ull,
    };
    const auto& leaves = wreath->scene.textures.at(wreath->scene.meshes[1].texture.value());
    if (!leaves.anisotropic_4x || !native_scene::valid_texture_mips(leaves) ||
        opacity_hash(leaves.rgba) != wreath_opacity[0] ||
        !std::ranges::equal(leaves.lower_mips, std::span(wreath_opacity).subspan<1>(), {}, opacity_hash))
        throw std::runtime_error("Door wreath lost its authored opacity mip levels or cutout sampler");
}

void check_furnishing_water(const std::filesystem::path& romfs) {
    struct Fixture { std::string_view model, variant; uint32_t bones, indices; bool ramp; };
    const std::array fixtures{
        Fixture{"FtrBambooSomen", {}, 1, 36, false},
        Fixture{"FtrBathHinoki", "FtrBathHinokiReBody0", 1, 192, true},
        Fixture{"FtrBathSquare", "FtrBathSquareReBody0", 1, 204, false},
        Fixture{"FtrBathYuzu", {}, 7, 282, false},
        Fixture{"FtrFountain", "FtrFountainReBody0", 1, 660, false},
        Fixture{"Ftr8fairFountain", {}, 1, 978, false},
    };
    for (const auto& fixture : fixtures) {
        const native_scene::GameAssetArchive resource(romfs, fixture.model);
        const auto asset = resource.furniture(fixture.model, fixture.bones, {fixture.variant}, {});
        if (!asset || asset->scene.meshes.size() < 2)
            throw std::runtime_error("Furniture loses its base around water: " + std::string(fixture.model));
        const auto& meshes = asset->scene.meshes;
        const auto water = std::ranges::find_if(meshes, [](const auto& mesh) { return bool(mesh.furnishing_water); });
        if (water == meshes.end() || !water->texture || water->indices.size() != fixture.indices || water->alpha_blend ||
            water->surface_normals.size() != water->positions.size() || water->surface_tangents.size() != water->positions.size())
            throw std::runtime_error("Incomplete original surface at " + std::string(fixture.model));
        const auto& material = *water->furnishing_water;
        if (!asset->scene.textures.at(*water->texture).bc5_signed ||
            !asset->scene.textures.at(material.second_normal).bc5_signed ||
            bool(material.fog_ramp) != fixture.ramp || (material.fog_ramp &&
                (asset->scene.textures.at(*material.fog_ramp).height != 1 || !asset->scene.textures.at(*material.fog_ramp).srgb)))
            throw std::runtime_error("Incomplete original water textures at " + std::string(fixture.model));
    }
}

void check_excited_sparkle(const std::filesystem::path& romfs) {
    constexpr std::string_view name = "Mnp_ExciterdL";
    native_scene::GameReactionArchive archive(romfs);
    const auto scene = archive.decode(name, 0, 0);
    if (scene.meshes.size() != 1 || scene.textures.size() != 1)
        throw std::runtime_error("Excited sparkle did not resolve its authored emitter");
    const auto& mesh = scene.meshes.front();
    const auto& texture = scene.textures.at(mesh.texture.value());
    if (!mesh.soft_depth || !mesh.soft_depth->optical_density || mesh.soft_depth->fade_range != 0.f ||
        mesh.soft_depth->alpha_reference != 0.f || texture.width != 128 || texture.height != 128 ||
        texture.srgb || !texture.clamp || mesh.indices.size() != 6)
        throw std::runtime_error("Excited sparkle lost its twink02 texture or hard-depth optical output");
}

void check_cheering(const std::filesystem::path& romfs) {
    native_scene::GameReactionArchive archive(romfs);
    for (const auto effect : {"Mnp_Cheering", "Mnp_Cheering_side"}) {
        for (uint32_t material = 0; material < 9; ++material) {
            const auto decoded = archive.decode(effect, material, 0);
            const auto& mesh = decoded.meshes.at(0);
            const auto& mask = decoded.textures.at(mesh.texture.value());
            const auto columns = material < 3 ? 3u : 4u;
            const auto cell = material < 3 ? material : material - 3;
            const float left = float(cell % columns) / columns;
            const float bottom = float(cell / columns);
            if (!mesh.soft_depth || !mesh.soft_depth->optical_density || mesh.soft_depth->fade_range != .5f ||
                !mask.clamp || mask.width != 100 * columns || mask.height != 350 ||
                mesh.texcoords.at(0) != std::array{left, bottom} ||
                mesh.texcoords.at(2) != std::array{float(cell % columns + 1) / columns, bottom + 1.f})
                throw std::runtime_error("Cheering lost its authored mask, atlas cells or depth fade");
        }
    }
}

void check_joy_materials(const std::filesystem::path& romfs) {
    using namespace native_scene;
    GameReactionArchive archive(romfs);
    const auto texture_is = [](const Texture& image, uint32_t extent, bool srgb, bool clamp) {
        return image.width == extent && image.height == extent && image.srgb == srgb && image.clamp == clamp &&
               image.rgba.size() == texture_payload_bytes(image) && valid_texture_mips(image) &&
               image.lower_mips.size() + 1 == std::bit_width(extent);
    };
    const auto channel_swizzle_is = [](const Texture& texture, bool split_alpha) {
        bool distinct_alpha = false;
        const auto check = [&](const std::vector<uint8_t>& level) {
            for (size_t i = 0; i < level.size(); i += 4) {
                if (level[i] != level[i + 1] || level[i] != level[i + 2]) return false;
                distinct_alpha |= level[i] != level[i + 3];
                if (!split_alpha && distinct_alpha) return false;
            }
            return true;
        };
        return check(texture.rgba) && std::ranges::all_of(texture.lower_mips, check) && split_alpha == distinct_alpha;
    };
    const auto flower = archive.decode("Mnp_HappyFlowerLayered", 0, 0);
    const auto legacy_flower = archive.decode("Mnp_HappyFlower", 0, 0);
    const auto& mesh = flower.meshes.at(0);
    const auto& old = legacy_flower.meshes.at(0);
    if (flower.meshes.size() != 1 || flower.textures.size() != 3 || mesh.texture != 0 || !mesh.alpha_blend ||
        mesh.positions.size() != 4 || mesh.indices.size() != 6 || mesh.texcoords.front() != std::array{0.f, 0.f} ||
        mesh.texcoords[2] != std::array{1.f, 1.f} || old.positions.size() != 10 || old.indices.size() != 24 ||
        legacy_flower.textures.size() != 1 ||
        flower.textures[0].rgba != legacy_flower.textures[0].rgba || old.soft_depth || !mesh.soft_depth ||
        mesh.soft_depth->fade_range != 1.f || mesh.soft_depth->alpha_reference != 0.f ||
        !mesh.soft_depth->optical_density || !mesh.soft_depth->particle_surface ||
        mesh.soft_depth->particle_surface->mode != ParticleSurfaceMode::layer_mix ||
        mesh.soft_depth->particle_surface->secondary_texture != 1 || mesh.soft_depth->particle_surface->mask_texture != 2 ||
        !texture_is(flower.textures[0], 64, true, true) || !texture_is(flower.textures[1], 256, true, true) ||
        !texture_is(flower.textures[2], 128, false, true) || !channel_swizzle_is(flower.textures[2], true))
        throw std::runtime_error("Joy flower lost its original primitive, color layers or two-channel mask");
    for (uint32_t item = 0; item < 2; ++item) {
        const auto ripple = archive.decode("Mnp_HappyRippleWarped", item, 0);
        const auto legacy_ripple = archive.decode("Mnp_HappyRipple", item, 0);
        const auto& quad = ripple.meshes.at(0);
        if (ripple.meshes.size() != 1 || ripple.textures.size() != 2 || quad.texture != 0 || !quad.alpha_blend ||
            quad.indices.size() != 6 || legacy_ripple.textures.size() != 1 || legacy_ripple.meshes[0].soft_depth ||
            !quad.soft_depth || quad.soft_depth->fade_range != 1.f || quad.soft_depth->alpha_reference != 0.f ||
            !quad.soft_depth->optical_density || !quad.soft_depth->particle_surface ||
            quad.soft_depth->particle_surface->mode != ParticleSurfaceMode::warped_mask ||
            quad.soft_depth->particle_surface->secondary_texture != 1 || quad.soft_depth->particle_surface->mask_texture ||
            !texture_is(ripple.textures[0], 128, false, false) || !channel_swizzle_is(ripple.textures[0], false) ||
            !texture_is(ripple.textures[1], item ? 256 : 128, false, false) || !channel_swizzle_is(ripple.textures[1], false))
            throw std::runtime_error("Joy ripple lost its original noise, mask or optical soft depth");
        const auto& legacy_mask = legacy_ripple.textures[0].rgba;
        for (size_t i = 3; i < legacy_mask.size(); i += 4)
            if (legacy_mask[i] != ripple.textures[1].rgba[i])
                throw std::runtime_error("Joy ripple mask alpha differs from its original BC4 channel");
    }
    const auto sparkle = archive.decode("Mnp_HappySparkle", 0, 0);
    const auto generic = archive.decode("Mnp_Billboard", 0x3c9, 0x6bcf3719);
    const auto& quad = sparkle.meshes.at(0);
    if (sparkle.meshes.size() != 1 || sparkle.textures.size() != 1 || quad.texture != 0 || !quad.alpha_blend ||
        quad.indices.size() != 6 || !texture_is(sparkle.textures[0], 256, false, true) ||
        !channel_swizzle_is(sparkle.textures[0], false) || !quad.soft_depth || !quad.soft_depth->optical_density ||
        quad.soft_depth->alpha_reference != 0.f || quad.soft_depth->fade_range != 0.f || !quad.soft_depth->particle_surface ||
        quad.soft_depth->particle_surface->mode != ParticleSurfaceMode::optical_sprite ||
        quad.soft_depth->particle_surface->secondary_texture != 0 || quad.soft_depth->particle_surface->mask_texture ||
        generic.textures.size() != 1 || generic.meshes.at(0).soft_depth)
        throw std::runtime_error("Joy sparkle lost its original alpha or independent optical billboard");
    for (size_t i = 3; i < generic.textures[0].rgba.size(); i += 4)
        if (generic.textures[0].rgba[i] != sparkle.textures[0].rgba[i])
            throw std::runtime_error("Joy sparkle alpha differs from the original circle07 mask");
    const auto love = archive.decode("Mnp_LoveSparkle", 0, 0);
    const auto& love_quad = love.meshes.at(0);
    if (love.meshes.size() != 1 || love.textures.size() != 1 || !love_quad.alpha_blend ||
        love_quad.texcoords != quad.texcoords || love.textures[0].rgba != sparkle.textures[0].rgba ||
        love.textures[0].lower_mips != sparkle.textures[0].lower_mips || !love_quad.soft_depth ||
        !love_quad.soft_depth->optical_density || love_quad.soft_depth->fade_range != 1.f ||
        love_quad.soft_depth->alpha_reference != 0.f || !love_quad.soft_depth->particle_surface ||
        love_quad.soft_depth->particle_surface->mode != ParticleSurfaceMode::optical_sprite)
        throw std::runtime_error("Love sparkle lost its original mask or depth fade");
    for (const auto model : {"Mnp_HappyFlowerLayered", "Mnp_HappyRippleWarped", "Mnp_HappySparkle"}) {
        bool rejected = false;
        try { archive.decode(model, 2, 0); }
        catch (const std::invalid_argument&) { rejected = true; }
        if (!rejected) throw std::runtime_error("unsupported Joy asset material was admitted");
    }
    bool rejected = false;
    try { archive.decode("Mnp_LoveSparkle", 1, 0); }
    catch (const std::invalid_argument&) { rejected = true; }
    if (!rejected) throw std::runtime_error("unsupported Love sparkle material was admitted");
}

void check_soft_depth_materials(const std::filesystem::path& romfs) {
    using native_scene::ActorAssetKind;
    native_scene::GameReactionArchive reactions(romfs);
    for (const auto& [name, indices] : {std::pair{"Ftr_BathHinoki", 480u}, std::pair{"Ftr_BambooSomen", 1296u}}) {
        const auto flow = reactions.decode(name, 0, 0);
        const auto& mesh = flow.meshes.at(0);
        const auto& atlas = flow.textures.at(mesh.texture.value());
        if (mesh.indices.size() != indices || !mesh.alpha_blend || !mesh.soft_depth || !mesh.soft_depth->furnishing_flow ||
            mesh.surface_normals.size() != mesh.positions.size() || mesh.surface_tangents.size() != mesh.positions.size() ||
            !native_scene::valid_vertex_coverage(mesh) || mesh.vertex_coverage.size() != mesh.positions.size() ||
            atlas.width != 388 || atlas.height != 258 || atlas.srgb)
            throw std::runtime_error("Furnishing flow lost its original particle model, masks or normals");
        const auto rings = reactions.decode(name, 1, 0);
        const auto& ring = rings.meshes.at(0);
        if (!ring.soft_depth || ring.soft_depth->furnishing_impact != native_scene::FurnishingImpact::ring ||
            ring.indices.size() != 6 || rings.textures.at(0).width != 130 || rings.textures.at(0).height != 130)
            throw std::runtime_error("Furnishing impact ring lost its authored masks");
        const auto splash = reactions.decode(name, 2, 0);
        const auto& particles = splash.meshes.at(0);
        if (!particles.soft_depth || particles.soft_depth->furnishing_impact != native_scene::FurnishingImpact::splash ||
            particles.indices.size() != 264 || particles.surface_normals.size() != particles.positions.size() ||
            !native_scene::valid_vertex_coverage(particles) || splash.textures.at(0).width != 128)
            throw std::runtime_error("Furnishing splash lost its authored geometry or coverage");
    }
    const auto steam = reactions.decode("Ftr_BathHinoki", 3, 0);
    const auto& plume = steam.meshes.at(0);
    const auto& steam_masks = steam.textures.at(plume.texture.value());
    if (!plume.alpha_blend || !plume.soft_depth || !plume.soft_depth->furnishing_steam ||
        plume.soft_depth->fade_range != 3.f || plume.indices.size() != 6 ||
        steam_masks.width != 130 || steam_masks.height != 130)
        throw std::runtime_error("Furnishing steam lost its original masks or soft depth");
    const auto tail = reactions.decode("Ftr_BathHinoki", 4, 0);
    const auto& stream = tail.meshes.at(0);
    const auto& ramp = tail.textures.at(stream.texture.value());
    if (!stream.soft_depth || !stream.soft_depth->furnishing_flow || !stream.soft_depth->furnishing_shutoff ||
        stream.indices.size() != 480 || ramp.rgba.at(4 * (131 * ramp.width + 32)) <=
                                        ramp.rgba.at(4 * (194 * ramp.width + 32)))
        throw std::runtime_error("Furnishing shutoff lost its authored stream or descending mask");
    using Flame = native_scene::furnishing_flame::Style;
    const auto fire = reactions.flame("Ftr_Fireplace");
    const auto& flame = fire.meshes.at(0);
    const auto& flame_atlas = fire.textures.at(flame.texture.value());
    if (!flame.alpha_blend || !flame.soft_depth || flame.soft_depth->flame != Flame::fireplace ||
        flame.soft_depth->fade_range != 8.f || flame_atlas.width != 394 || flame_atlas.height != 258 ||
        flame_atlas.srgb || std::abs(flame.positions.at(0)[1] - 1.9f) > 1e-6f)
        throw std::runtime_error("Fireplace lost its original flame inputs or depth fade");
    const auto fire_pixel = [&](uint32_t x, uint32_t y) {
        return std::span(flame_atlas.rgba).subspan(4u * (y * flame_atlas.width + x), 4u);
    };
    if (!std::ranges::equal(fire_pixel(0, 65), fire_pixel(128, 65)) ||
        !std::ranges::equal(fire_pixel(387, 129), fire_pixel(131, 129)))
        throw std::runtime_error("Fireplace lost its wrapped texture borders");
    const auto campfire = reactions.flame("Ftr_Campfire");
    const auto bonfire = reactions.flame("Ftr_Bonfire");
    for (const auto& [scene, style] : {std::pair{&campfire, Flame::campfire}, std::pair{&bonfire, Flame::bonfire}}) {
        const auto& mesh = scene->meshes.at(0);
        const auto& atlas = scene->textures.at(mesh.texture.value());
        if (!mesh.alpha_blend || !mesh.soft_depth || mesh.soft_depth->flame != style ||
            std::abs(mesh.soft_depth->fade_range - 4.2887f) > 0.00001f ||
            atlas.width != 394 || atlas.height != 258 || atlas.srgb ||
            std::abs(mesh.positions.at(0)[1] - 2.8f) > 1e-6f)
            throw std::runtime_error("Outdoor flame lost its authored depth fade, origin, or texture atlas");
    }
    if (campfire.textures.at(0).rgba == bonfire.textures.at(0).rgba)
        throw std::runtime_error("Outdoor flame variants lost their distinct silhouettes");
    const auto smoke = reactions.decode(native_scene::fire_smoke::asset, 0, 0);
    const auto& smoke_quad = smoke.meshes.at(0);
    if (!smoke_quad.alpha_blend || !smoke_quad.soft_depth || !smoke_quad.soft_depth->particle_surface ||
        smoke_quad.soft_depth->particle_surface->mode != native_scene::ParticleSurfaceMode::fire_smoke ||
        smoke_quad.soft_depth->fade_range != 0.f || smoke_quad.positions.size() != 4 || smoke_quad.indices.size() != 6 ||
        smoke.textures.size() != 2 || !smoke.textures[0].clamp || smoke.textures[1].clamp)
        throw std::runtime_error("Outdoor smoke lost its shared shape and noise maps");
    for (const auto& map : smoke.textures)
        if (map.srgb || map.width != 128 || map.height != 128 || map.lower_mips.size() != 7 ||
            !native_scene::valid_texture_mips(map))
            throw std::runtime_error("Outdoor smoke lost its original mask mip chain");
    using namespace native_scene::fountain_effects;
    for (const auto& effect : native_scene::fountain_effects::effects) {
        for (uint32_t layer = 0; layer < effect.layers.size(); ++layer) {
            const auto* material = effect.layers[layer];
            if (!material) continue;
            const auto fountain = reactions.decode(effect.name, layer, 0);
            const auto& mesh = fountain.meshes.at(0);
            const auto& texture = fountain.textures.at(mesh.texture.value());
            if (!mesh.alpha_blend || !mesh.soft_depth || mesh.soft_depth->fountain != material->layer ||
                mesh.indices.size() != (material->index_count ? material->index_count : 6) ||
                mesh.casts_directional_shadow || texture.srgb)
                throw std::runtime_error("Fountain lost its authored mesh and particle variant");
            if (!material->index_count && mesh.soft_depth->furnishing_impact != native_scene::FurnishingImpact::ring)
                throw std::runtime_error("Fountain ring missed the water height pass");
            const auto jet_width = material->layer == Layer::jet ? 518u : material->layer == Layer::column ? 388u : 390u;
            if (material->index_count && (texture.width != jet_width ||
                                          mesh.surface_normals.size() != mesh.positions.size() ||
                                          mesh.surface_tangents.size() != mesh.positions.size() ||
                                          !native_scene::valid_vertex_coverage(mesh)))
                throw std::runtime_error("Fountain jet lost its original maps, coverage, or normal stream");
        }
    }
    struct EmberFixture { std::string_view model, variant; float intensity; };
    for (const auto& fixture : {EmberFixture{"FtrFireplace", "FtrFireplaceReBody0", 2.f},
                                EmberFixture{"FtrCampfire", {}, 3.5f}}) {
        const native_scene::GameAssetArchive body(romfs, fixture.model);
        const auto asset = body.furniture(fixture.model, 1, {fixture.variant}, {});
        if (!asset || asset->scene.meshes.size() != 1 || !asset->scene.meshes.front().surface_emission)
            throw std::runtime_error("Missing authored ember surface for " + std::string(fixture.model));
        const auto& embers = *asset->scene.meshes.front().surface_emission;
        const auto& ember_map = asset->scene.textures.at(embers.texture);
        if (embers.intensity != fixture.intensity || embers.edge ||
            ember_map.width != 768 || ember_map.height != 768 || !ember_map.srgb)
            throw std::runtime_error("Missing original ember RGB map or intensity for " + std::string(fixture.model));
    }
    const auto confetti = reactions.decode("Mnp_Confetti", 0, 0);
    const auto& paper = confetti.meshes.at(0);
    const auto& cutout = confetti.textures.at(paper.texture.value());
    if (!paper.alpha_blend || !paper.soft_depth || !paper.soft_depth->unlit_pigment ||
        paper.soft_depth->optical_density || paper.soft_depth->fade_range != 0.f ||
        paper.soft_depth->alpha_reference != .5f ||
        paper.indices != std::vector<uint32_t>{0, 1, 2, 0, 2, 3, 0, 2, 1, 0, 3, 2} ||
        std::abs(paper.texcoords.at(0)[0] - .305f) > 1e-6f ||
        std::abs(paper.texcoords.at(2)[1] - .695f) > 1e-6f ||
        cutout.width != 64 || cutout.height != 64 || cutout.srgb ||
        cutout.rgba[(32 * 64 + 32) * 4 + 3] <= cutout.rgba[3])
        throw std::runtime_error("Confetti lost its authored paper cutout, pigment, or back face");
    const auto ambient = reactions.decode("Env_Paper", 0, 0);
    const auto& curved_paper = ambient.meshes.at(0);
    const auto& paper_mask = ambient.textures.at(curved_paper.texture.value());
    if (curved_paper.alpha_blend || curved_paper.front_faces_only || !curved_paper.rigid_wave ||
        curved_paper.alpha_cutoff != std::nextafter(.05f, 1.f) || curved_paper.positions.size() != 18 ||
        curved_paper.indices.size() != 48 || curved_paper.texcoords.size() != 18 ||
        paper_mask.width != 64 || paper_mask.height != 64 || paper_mask.srgb ||
        paper_mask.rgba[(32 * 64 + 32) * 4 + 3] <= paper_mask.rgba[3])
        throw std::runtime_error("Festivale ambient paper lost its original curved geometry or depth-writing mask");
    for (uint32_t slot = 0; slot < 8; ++slot) {
        const bool large_star = slot == 6;
        const bool small_star = slot == 7;
        const auto sparkle = reactions.decode("Mnp_Praise", slot, 0);
        const auto& mesh = sparkle.meshes.at(0);
        const auto& mask = sparkle.textures.at(mesh.texture.value());
        const auto u_span = large_star ? 1.f : small_star ? .3f : 1.9f / 3.f;
        if (!mesh.alpha_blend || !mesh.soft_depth || !mesh.soft_depth->optical_density ||
            mesh.soft_depth->fade_range != 1.f || mesh.indices.size() != 12 ||
            mask.srgb || mask.width != (large_star ? 64 : small_star ? 128 : 384) ||
            mask.height != (large_star ? 64 : small_star ? 128 : 256) ||
            std::abs(mesh.texcoords[3][0] - mesh.texcoords[0][0] - u_span) > 1e-6f)
            throw std::runtime_error("Ta-da lost its authored sparkle map, tumble faces, or depth fade");
    }
    for (const auto name : {"Mnp_CryL", "Mnp_CryR", "Mnp_Cry_DropL", "Mnp_Cry_DropR"}) {
        const bool held = std::string_view(name).starts_with("Mnp_Cry_Drop");
        const auto first = reactions.decode(name, 0, 0);
        const auto later = reactions.decode(name, held ? 1 : 5, 0);
        const auto& mesh = first.meshes.at(0);
        const auto& mask = first.textures.at(mesh.texture.value());
        if (!mesh.alpha_blend || !mesh.soft_depth || !mesh.soft_depth->optical_density ||
            mask.srgb || mask.width != 64 || mask.height != 64 ||
            mask.rgba == later.textures.at(later.meshes.at(0).texture.value()).rgba)
            throw std::runtime_error("Sorrow lost its original warped opacity or depth fade");
    }
    const auto mouth_puff = reactions.decode("Mnp_Sigh", 0, 0);
    const auto& puff_mesh = mouth_puff.meshes.at(0);
    const auto& puff_atlas = mouth_puff.textures.at(puff_mesh.texture.value());
    if (!puff_mesh.alpha_blend || !puff_mesh.soft_depth || !puff_mesh.soft_depth->optical_density ||
        puff_mesh.soft_depth->fade_range != 1.f || puff_atlas.width != 16 || puff_atlas.height != 64 ||
        puff_atlas.srgb || puff_atlas.clamp)
        throw std::runtime_error("Sighing lost its repeating mouth puff mask or depth fade");
    const auto first_smoke = reactions.decode("Mnp_Sigh", 1, 0);
    const auto scrolled_smoke = reactions.decode("Mnp_Sigh", 13, 0);
    const auto& smoke_mesh = first_smoke.meshes.at(0);
    const auto& smoke_atlas = first_smoke.textures.at(smoke_mesh.texture.value());
    const auto& scrolled_atlas = scrolled_smoke.textures.at(scrolled_smoke.meshes.at(0).texture.value());
    if (!smoke_mesh.alpha_blend || !smoke_mesh.soft_depth || !smoke_mesh.soft_depth->optical_density ||
        smoke_mesh.soft_depth->fade_range != 1.f || smoke_atlas.srgb || !smoke_atlas.clamp ||
        smoke_atlas.width != scrolled_atlas.width || smoke_atlas.height != scrolled_atlas.height ||
        smoke_atlas.rgba == scrolled_atlas.rgba || smoke_atlas.rgba[3] != 0 ||
        smoke_atlas.rgba[(size_t(smoke_atlas.width) * (smoke_atlas.height / 2) + smoke_atlas.width / 2) * 4 + 3] == 0)
        throw std::runtime_error("Sighing lost its layered smoke opacity or animated mask");
    const auto aura_first = reactions.decode("Mnp_AddScaring", 0, 0);
    const auto aura_held = reactions.decode("Mnp_AddScaring", 5, 0);
    const auto& aura = aura_held.meshes.at(0);
    const auto& aura_mask = aura_held.textures.at(aura.texture.value());
    if (!aura.alpha_blend || !aura.soft_depth || !aura.soft_depth->unlit_pigment || aura.soft_depth->near_surface ||
        !aura.soft_depth->multiply_tint || aura.indices.size() != 6 ||
        aura.soft_depth->fade_range != 1.f || aura_mask.width != 128 || aura_mask.height != 128 ||
        aura_mask.rgba == aura_first.textures.at(aura_first.meshes.at(0).texture.value()).rgba)
        throw std::runtime_error("Scare lost its three-texture aura and evolving cutout");
    for (const auto name : {"Mnp_Shem_Line", "Mnp_Shem_Line_Skk"}) {
        const auto tint = reactions.decode(name, 0, 0);
        const auto lines = reactions.decode(name, 3, 0);
        const auto& shade = tint.meshes.at(0);
        const auto& strokes = lines.meshes.at(0);
        if (!shade.alpha_blend || !shade.soft_depth || !shade.soft_depth->optical_density ||
            !shade.soft_depth->near_surface || shade.soft_depth->fade_range != 4.f ||
            !strokes.alpha_blend || !strokes.soft_depth || !strokes.soft_depth->unlit_pigment ||
            !strokes.soft_depth->near_surface || !strokes.soft_depth->multiply_tint || strokes.soft_depth->fade_range != 5.f ||
            std::abs(shade.texcoords[0][1] + 1.7f) > 1e-6f ||
            std::abs(strokes.texcoords[0][1] - .075f) > 1e-6f)
            throw std::runtime_error("Scare lost its fitted forehead shade or strokes");
    }
    constexpr auto cloud_phases = native_scene::reaction_particles::thought_cloud_phases;
    const auto left_cloud = reactions.decode("Mnp_AbsentMind", 0, 0);
    const auto right_cloud = reactions.decode("Mnp_AbsentMind", cloud_phases, 0);
    const auto changing_cloud = reactions.decode("Mnp_AbsentMind", 2, 0);
    const auto& cloud_mesh = left_cloud.meshes.at(0);
    const auto& cloud = left_cloud.textures.at(cloud_mesh.texture.value());
    const auto& mirrored_cloud = right_cloud.textures.at(right_cloud.meshes.at(0).texture.value());
    if (!cloud_mesh.alpha_blend || !cloud_mesh.soft_depth || !cloud_mesh.soft_depth->optical_density ||
        !cloud_mesh.soft_depth->hdr_optical_density ||
        cloud_mesh.soft_depth->fade_range != 1.f || cloud_mesh.soft_depth->palette_terminal != .95f ||
        cloud.width != 128 || cloud.height != 128 || cloud.srgb || cloud.rgba == mirrored_cloud.rgba ||
        cloud.rgba == changing_cloud.textures.at(changing_cloud.meshes.at(0).texture.value()).rgba)
        throw std::runtime_error("Absent-Minded lost its original cloud layers or mirrored silhouette");
    for (size_t y = 0; y < cloud.height; ++y)
        for (size_t x = 0; x < cloud.width; ++x)
            if (cloud.rgba[(y * cloud.width + x) * 4 + 3] !=
                mirrored_cloud.rgba[(y * cloud.width + cloud.width - 1 - x) * 4 + 3])
                throw std::runtime_error("Absent-Minded mirrored the animated watercolor with the cloud outline");
    const auto bubble = reactions.decode("Mnp_AbsentMind", 2 * cloud_phases, 0);
    const auto& bubble_mesh = bubble.meshes.at(0);
    const auto& bubble_mask = bubble.textures.at(bubble_mesh.texture.value());
    if (!bubble_mesh.alpha_blend || !bubble_mesh.soft_depth || !bubble_mesh.soft_depth->optical_density ||
        bubble_mesh.soft_depth->fade_range != 1.f || bubble_mask.width != 32 || bubble_mask.height != 32)
        throw std::runtime_error("Absent-Minded lost its original bubble outline or soft depth");
    const auto cheek_scene = reactions.decode("Mnp_Angry", 0, 0);
    const auto& cheek = cheek_scene.meshes.at(0);
    const auto& cheek_mask = cheek_scene.textures.at(cheek.texture.value());
    if (cheek.positions.size() != 22 || cheek.indices.size() != 60 || !cheek.alpha_blend ||
        cheek.positions.front() != std::array{1.f, -.5493972897529602f, -.5860500335693359f} ||
        !cheek.soft_depth || !cheek.soft_depth->near_surface || !cheek.soft_depth->optical_density ||
        cheek.soft_depth->surface_cutoff != 7.f || cheek_mask.width != 128 || cheek_mask.height != 64)
        throw std::runtime_error("Outraged lost its authored curved cheek surface or depth bounds");
    for (const auto name : {"Mnp_AngrySmokeHigh", "Mnp_AngrySmokeLow"}) {
        const auto starter = reactions.decode(name, 0, 0);
        if (starter.textures.at(starter.meshes.at(0).texture.value()).width != 256)
            throw std::runtime_error("Outraged lost the starter steam cutout");
        for (uint32_t cell = 0; cell < 4; ++cell) {
            const auto smoke = reactions.decode(name, cell + 1, 0);
            const auto& steam = smoke.meshes.at(0);
            const auto& map = smoke.textures.at(steam.texture.value());
            if (!steam.soft_depth || steam.soft_depth->normal_billboard_shadow != std::array{.75f, .75f, .67f} ||
                steam.texcoords.front()[0] != float(cell) / 4.f || map.width != 512 || map.height != 128 || map.srgb)
                throw std::runtime_error("Outraged lost the normal-mapped steam frame or palette");
        }
    }
    for (uint32_t material = 0; material < 20; ++material) {
        const auto scene = reactions.decode("Mnp_Love", material, 0);
        const auto& mesh = scene.meshes.at(0);
        const auto& texture = scene.textures.at(mesh.texture.value());
        const bool glow = material == 0, sparkles = material == 19;
        if (mesh.positions.size() != 4 || !mesh.alpha_blend || mesh.alpha_cutoff ||
            !mesh.soft_depth || mesh.soft_depth->fade_range != 1.f ||
            !mesh.soft_depth->optical_density || mesh.soft_depth->love_glow != glow ||
            texture.width != (glow ? 388u : sparkles ? 256u : 768u) ||
            texture.height != (glow ? 260u : sparkles ? 256u : 768u))
            throw std::runtime_error("Love lost a stock heart tile, glow or sparkle material");
        if (glow && (texture.rgba.at((258 * texture.width) * 4) != 255 ||
                     texture.rgba.at((259 * texture.width) * 4 + 1) != 255 ||
                     texture.rgba.at((259 * texture.width + 255) * 4 + 2) != 0))
            throw std::runtime_error("Love glow lost the authored pigment or mask curves");
    }

    for (const auto name : {"Mnp_Sleepy", "Mnp_Sleep"}) {
        for (uint32_t material = 0; material < 2; ++material) {
            const auto scene = reactions.decode(name, material, 0);
            const auto& mesh = scene.meshes.at(0);
            const auto& mask = scene.textures.at(mesh.texture.value());
            const auto side = material == 0 ? 32u : 256u;
            if (mesh.positions.size() != 4 || !mesh.alpha_blend || mesh.alpha_cutoff ||
                !mesh.soft_depth || !mesh.soft_depth->optical_density || mesh.soft_depth->fade_range != 1.f ||
                mesh.soft_depth->sleep_bubble_warp != (material == 0 ? .45f : 0.f) ||
                mask.width != 132u + side || mask.height != std::max(128u, side) + 2u || !mask.clamp)
                throw std::runtime_error("Sleep bubble lost its outline, burst atlas, or depth fade");
        }
    }

    for (uint32_t material = 0; material < 4; ++material) {
        const auto oops = reactions.decode("Mnp_Oops", material, 0);
        const auto& mesh = oops.meshes.at(0);
        const auto& texture = oops.textures.at(mesh.texture.value());
        const bool star = material < 2;
        if (!mesh.alpha_blend || !mesh.soft_depth || !mesh.soft_depth->optical_density ||
            mesh.soft_depth->oops_star_depth_bias.value_or(0.f) != (star ? 13.f : 0.f) ||
            mesh.soft_depth->fade_range != (star ? 1.f : .5f) ||
            texture.width != (star ? 130u : 256u) || texture.height != (star ? 131u : 256u))
            throw std::runtime_error("Oops lost its layered star mask or triangular atlas");
        if (star) {
            const auto palette = texture.rgba.end() - 4 * texture.width;
            if (palette[0] != (material == 0 ? 220u : 144u) || palette[2] != (material == 0 ? 100u : 242u))
                throw std::runtime_error("Oops lost the authored falling or rebounding star palette");
        } else if (mesh.texcoords.front() != std::array{float(material - 2) / 2.f, 0.f} ||
                   mesh.texcoords[2] != std::array{float(material - 1) / 2.f, 1.f}) {
            throw std::runtime_error("Oops lost an authored triangle animation tile");
        }
    }
    for (uint32_t material = 0; material < 3; ++material) {
        const auto chill = reactions.decode("Mnp_Chill", material, 0);
        const auto& mesh = chill.meshes.at(0);
        const auto& texture = chill.textures.at(mesh.texture.value());
        constexpr std::array positions{4u, 240u, 16u}, indices{6u, 1062u, 108u};
        const auto wind = material == 2 ? std::nullopt : std::optional{material == 0
            ? native_scene::ReactionWind::ribbon : native_scene::ReactionWind::wisp};
        if (!mesh.alpha_blend || !mesh.soft_depth || !mesh.soft_depth->optical_density ||
            mesh.soft_depth->reaction_wind != wind || mesh.soft_depth->fade_range != (wind ? 3.f : 1.f) ||
            mesh.positions.size() != positions[material] || mesh.indices.size() != indices[material] ||
            texture.width != (material == 0 ? 772u : 128u) || texture.height != (material == 0 ? 258u : 128u))
            throw std::runtime_error("Cold Chill lost its authored wind masks or embedded geometry");
        if (material == 1 && (!native_scene::valid_vertex_coverage(mesh) ||
            std::ranges::count(mesh.vertex_coverage, 1.f) != 214 ||
            std::ranges::count(mesh.vertex_coverage, 0.f) != 12))
            throw std::runtime_error("Cold Chill wisp lost its authored vertex opacity");
    }
    for (const auto& effect : native_scene::tree_leaf_particles::effects) {
        const auto leaf = reactions.decode(effect.name, 0, 0);
        const auto& mesh = leaf.meshes.at(0);
        const bool paletted = effect.palette != UINT64_MAX;
        const auto mode = paletted ? native_scene::ParticleSurfaceMode::leaf_palette : native_scene::ParticleSurfaceMode::leaf;
        if (!mesh.alpha_blend || !mesh.soft_depth || !mesh.soft_depth->particle_surface ||
            mesh.soft_depth->particle_surface->mode != mode || mesh.soft_depth->alpha_reference != .5f ||
            mesh.positions.size() != 16 || mesh.indices.size() != 108 || leaf.textures.size() != (paletted ? 3 : 2) ||
            leaf.textures[0].srgb == paletted || !leaf.textures[1].bc5_signed)
            throw std::runtime_error("Tree leaf effect lost its authored mesh, masks, or signed normals");
        if (paletted && (mesh.soft_depth->particle_surface->mask_texture != 2 || !leaf.textures[2].srgb ||
            leaf.textures[2].height != 48 || (leaf.textures[2].width != 64 && leaf.textures[2].width != 128)))
            throw std::runtime_error("Green tree leaf effect lost its original season palette");
    }
    for (const auto& effect : native_scene::river_ripples::effects) {
        for (uint32_t layer = 0; layer < effect.layer_count(); ++layer) {
            const auto ripple = reactions.decode(effect.name, layer, 0);
            const auto& mesh = ripple.meshes.at(0);
            const auto& primary = ripple.textures.at(0);
            const auto& secondary = ripple.textures.at(1);
            const auto* geometry = effect.layers[layer].geometry;
            const bool pole = geometry == &native_scene::river_ripples::ring;
            if (!mesh.alpha_blend || !mesh.soft_depth || !mesh.soft_depth->particle_surface ||
                mesh.soft_depth->particle_surface->mode != native_scene::ParticleSurfaceMode::river_ripple ||
                mesh.soft_depth->alpha_reference != 0.f || mesh.texture != 0 ||
                mesh.soft_depth->particle_surface->secondary_texture != 1 || ripple.textures.size() != 2 ||
                mesh.positions.size() != (pole ? 76u : geometry ? 52u : 4u) ||
                mesh.texcoords.size() != mesh.positions.size() ||
                mesh.indices.size() != (pole ? 648u : geometry ? 288u : 12u) ||
                !primary.clamp || secondary.clamp || !native_scene::valid_texture_mips(primary) ||
                !native_scene::valid_texture_mips(secondary))
                throw std::runtime_error("River ripple lost its authored ribbon, glow quad, or texture bindings");
        }
    }
    for (const auto& effect : native_scene::swimming_wake::effects) {
        for (uint32_t layer = 0; layer < effect.count; ++layer) {
            const auto wake = reactions.decode(effect.name, layer, 0);
            const auto& mesh = wake.meshes.at(0);
            using native_scene::swimming_wake::Surface;
            const auto surface = effect.layers[layer].surface;
            if (native_scene::swimming_wake::is_depth_ring(surface)) {
                const bool shore = surface == Surface::shore_ring;
                const bool model = surface == Surface::ring_mesh || shore;
                if (!mesh.underwater_ring || mesh.underwater_ring->detail_texture != 1 ||
                    mesh.underwater_ring->shore_cutout != shore || mesh.alpha_cutoff != .5f ||
                    mesh.alpha_blend || mesh.soft_depth || mesh.casts_directional_shadow || !mesh.rigid_wave ||
                    (model ? mesh.positions.size() <= 4 : mesh.positions.size() != 4) ||
                    (shore && mesh.vertex_coverage.size() != mesh.positions.size()) ||
                    wake.textures.size() != 2 || wake.textures[0].clamp == shore || wake.textures[1].clamp ||
                    wake.textures[0].width != 128 || wake.textures[0].height != 128 ||
                    wake.textures[1].width != (shore ? 64u : 128u) ||
                    wake.textures[1].height != (shore ? 64u : 128u) ||
                    !std::ranges::all_of(wake.textures, native_scene::valid_texture_mips))
                    throw std::runtime_error("Underwater ring lost its original geometry, mask, or noise");
                continue;
            }
            if (surface == Surface::bubble) {
                const bool kick = native_scene::swimming_wake::clips_at_water_surface(effect.layers[layer]);
                if (!mesh.underwater_particle_ceiling ||
                    (kick ? *mesh.underwater_particle_ceiling != -4.7f : *mesh.underwater_particle_ceiling < 0.f) ||
                    mesh.alpha_cutoff != .5f || mesh.alpha_blend || mesh.soft_depth || !mesh.rigid_wave ||
                    mesh.casts_directional_shadow || mesh.positions.size() != 4 || wake.textures.size() != 1 ||
                    wake.textures[0].width != 64 || wake.textures[0].height != 64 || wake.textures[0].clamp ||
                    wake.textures[0].lower_mips.size() != 6 || !native_scene::valid_texture_mips(wake.textures[0]))
                    throw std::runtime_error("Underwater bubble lost its depth cutout, authored ceiling, or original mask");
                continue;
            }
            if (native_scene::swimming_wake::is_splash(surface)) {
                const bool sheet = surface == Surface::sheet;
                const auto mode = sheet ? native_scene::ParticleSurfaceMode::swimming_sheet :
                                          native_scene::ParticleSurfaceMode::swimming_foam;
                if (!mesh.soft_depth || !mesh.soft_depth->particle_surface || mesh.soft_depth->particle_surface->mode != mode ||
                    mesh.soft_depth->fade_range <= 0.f || mesh.positions.size() != 4 || mesh.indices.size() != 12 ||
                    wake.textures.size() != (sheet ? 3 : 1) || wake.textures[0].width != 128 || !wake.textures[0].clamp_v ||
                    !std::ranges::all_of(wake.textures, native_scene::valid_texture_mips) ||
                    (sheet && (!wake.textures[1].bc5_signed || wake.textures[2].width != 128)))
                    throw std::runtime_error("Swimming splash lost its authored map bindings or double-sided sheet");
                continue;
            }
            const bool model = surface == Surface::ribbon;
            const bool droplet = surface == Surface::droplet;
            const auto impact = droplet ? native_scene::FurnishingImpact::none :
                                model ? native_scene::FurnishingImpact::wake : native_scene::FurnishingImpact::wake_additive;
            if (!mesh.soft_depth || mesh.soft_depth->furnishing_impact != impact || mesh.soft_depth->water_droplet != droplet || !mesh.rigid_wave ||
                mesh.casts_directional_shadow || !native_scene::valid_vertex_coverage(mesh) ||
                mesh.positions.size() != (model ? 96u : 4u) || (model && mesh.vertex_coverage.empty()) ||
                wake.textures.size() != 1 || wake.textures[0].clamp == model ||
                !native_scene::valid_texture_mips(wake.textures[0]))
                throw std::runtime_error("Swimming wake lost its original geometry, coverage, or mask addressing");
        }
    }
    for (uint32_t material = 0; material < 16; ++material) {
        const auto heart = reactions.decode("Mnp_BrokenHeart", material, 0);
        const auto& mesh = heart.meshes.at(0);
        const auto& texture = heart.textures.at(mesh.texture.value());
        if (!mesh.alpha_blend || !mesh.soft_depth || !mesh.soft_depth->optical_density ||
            mesh.soft_depth->fade_range != 1.f || mesh.positions.size() != 4)
            throw std::runtime_error("Broken Heart lost its authored soft-depth particle");
        if (material < 12) {
            const auto tile = material < 9 ? material : material - 9;
            if (texture.width != 768 || texture.height != (material < 9 ? 768u : 256u) ||
                mesh.texcoords.front()[0] != float(tile % 3) / 3.f)
                throw std::runtime_error("Broken Heart lost an intact or crack atlas cell");
        } else if (material < 14) {
            if (texture.width != 32 || texture.height != 32)
                throw std::runtime_error("Broken Heart lost the splinter mask");
        } else if (texture.width != 512 || texture.height != 256 ||
                   mesh.texcoords.front()[0] != float(material - 14) / 2.f) {
            throw std::runtime_error("Broken Heart lost one of its halves");
        }
    }
    const auto first_splinter = reactions.decode("Mnp_BrokenHeart", 12, 0);
    const auto second_splinter = reactions.decode("Mnp_BrokenHeart", 13, 0);
    if (first_splinter.textures.at(0).rgba == second_splinter.textures.at(0).rgba)
        throw std::runtime_error("Broken Heart collapsed the paired splinter palettes");
    const auto flourish = reactions.decode("Mnp_Dance", 0, 0);
    const auto& circle = flourish.meshes.at(0);
    const auto& circle_mask = flourish.textures.at(circle.texture.value());
    if (!circle.alpha_blend || !circle.soft_depth || !circle.soft_depth->optical_density ||
        circle.soft_depth->fade_range != 1.f || circle_mask.srgb ||
        circle_mask.width != 128 || circle_mask.height != 128 ||
        circle_mask.rgba.at(0) != 255 || circle_mask.rgba.at(3) != 0)
        throw std::runtime_error("Flourish lost its circle opacity mask or depth fade");
    for (uint32_t slot = 0; slot < 18; ++slot) {
        const auto cell = slot % 9;
        const auto flourish_star = reactions.decode("Mnp_Dance", 1 + slot, 0);
        const auto& star = flourish_star.meshes.at(0);
        const auto& image = flourish_star.textures.at(star.texture.value());
        const auto flipped = uint32_t(slot >= 9);
        if (!star.alpha_blend || !star.soft_depth || !star.soft_depth->optical_density ||
            star.soft_depth->fade_range != 1.f || !image.srgb ||
            image.width != 192 || image.height != 192 ||
            star.texcoords.front() != std::array{float(cell % 3 + flipped) / 3, float(cell / 3) / 3} ||
            star.texcoords[2] != std::array{float(cell % 3 + 1 - flipped) / 3, float(cell / 3 + 1) / 3})
            throw std::runtime_error("Flourish lost its authored star atlas or depth fade");
    }
    for (uint32_t note = 0; note < 4; ++note) {
        const auto scene = reactions.decode("Mnp_Cheerful", note, 0);
        const auto& mesh = scene.meshes.at(0);
        const auto& image = scene.textures.at(mesh.texture.value());
        if (!mesh.alpha_blend || !mesh.soft_depth || !mesh.soft_depth->optical_density ||
            mesh.soft_depth->fade_range != 4.f || mesh.soft_depth->alpha_reference != 0.f ||
            !image.srgb || !image.clamp || image.width != 128 || image.height != 128 ||
            mesh.texcoords.front() != std::array{0.f, 0.f} || mesh.texcoords[2] != std::array{1.f, 1.f})
            throw std::runtime_error("Glee lost its authored musical note texture or depth fade");
    }
    for (uint32_t cell = 0; cell < 6; ++cell) {
        const auto sparkle = reactions.decode("Mnp_SmugFace", cell, 0);
        const auto& mesh = sparkle.meshes.at(0);
        const auto& mask = sparkle.textures.at(mesh.texture.value());
        if (!mesh.alpha_blend || !mesh.soft_depth || !mesh.soft_depth->optical_density ||
            mesh.soft_depth->fade_range != 1.f || mesh.soft_depth->alpha_reference != 0.f || mask.srgb ||
            mask.width != 384 || mask.height != 256 || mask.rgba.at(0) != 255 ||
            mesh.texcoords.front() != std::array{float(cell % 3) / 3, float(cell / 3) / 2} ||
            mesh.texcoords[2] != std::array{float(cell % 3 + 1) / 3, float(cell / 3 + 1) / 2})
            throw std::runtime_error("Smug lost its authored sparkle atlas or depth-fade material");
    }
    const auto sneeze = reactions.decode("Mnp_Sneeze", 0, 0);
    const auto& puff = sneeze.meshes.at(0);
    const auto& mask = sneeze.textures.at(puff.texture.value());
    if (!puff.alpha_blend || !puff.soft_depth || !puff.soft_depth->optical_density ||
        puff.soft_depth->fade_range != 2.f || puff.soft_depth->alpha_reference != 0.f ||
        mask.srgb || mask.width != 128 || mask.height != 128 ||
        mask.rgba.at(0) != 255 || mask.rgba.at(3) != 0 ||
        puff.texcoords.front() != std::array{0.f, 0.f} || puff.texcoords[2] != std::array{1.f, 1.f})
        throw std::runtime_error("Sneezing lost its authored opacity mask or depth-fade material");
    const auto surprise = reactions.decode("Mnp_Aha", 4, 0);
    const auto& glyph = surprise.meshes.at(0);
    if (!glyph.alpha_blend || !glyph.soft_depth || !glyph.soft_depth->optical_density ||
        glyph.soft_depth->fade_range != 1.f || glyph.soft_depth->alpha_reference != 0.f ||
        glyph.texcoords.front() != std::array{1.f / 3, .5f} || glyph.texcoords[2] != std::array{2.f / 3, 1.f})
        throw std::runtime_error("Surprise lost its authored atlas cell or particle opacity program");
    for (uint32_t cell = 0; cell < 12; ++cell) {
        const auto question = reactions.decode("Mnp_Question", cell, 0);
        const auto& mesh = question.meshes.at(0);
        const auto& atlas = question.textures.at(mesh.texture.value());
        if (!mesh.alpha_blend || !mesh.soft_depth || !mesh.soft_depth->optical_density ||
            mesh.soft_depth->fade_range != 1.f || mesh.soft_depth->alpha_reference != 0.f ||
            atlas.width != 576 || atlas.height != 768 ||
            mesh.texcoords.front() != std::array{float(cell % 3) / 3, float(cell / 3) / 4} ||
            mesh.texcoords[2] != std::array{float(cell % 3 + 1) / 3, float(cell / 3 + 1) / 4})
            throw std::runtime_error("Curiosity lost its authored atlas cell or particle opacity program");
    }
    for (uint32_t cell = 0; cell < 3; ++cell) {
        const auto bulb = reactions.decode("Mnp_IdeaBulb", cell, 0);
        const auto& mesh = bulb.meshes.at(0);
        const auto& atlas = bulb.textures.at(mesh.texture.value());
        if (!mesh.alpha_blend || !mesh.soft_depth || !mesh.soft_depth->optical_density ||
            mesh.soft_depth->fade_range != 1.f || mesh.soft_depth->alpha_reference != 0.f ||
            atlas.width != 576 || atlas.height != 192 ||
            mesh.texcoords.front() != std::array{float(cell) / 3, 0.f} ||
            mesh.texcoords[2] != std::array{float(cell + 1) / 3, 1.f})
            throw std::runtime_error("Inspiration lost its authored bulb atlas or depth-fade material");
    }
    for (uint32_t spark = 0; spark < 2; ++spark) {
        const auto scene = reactions.decode("Mnp_IdeaBulb", 3 + spark, 0);
        const auto& mesh = scene.meshes.at(0);
        const auto& texture = scene.textures.at(mesh.texture.value());
        if (!mesh.alpha_blend || !mesh.soft_depth || !mesh.soft_depth->optical_density ||
            mesh.soft_depth->fade_range != 1.f || mesh.soft_depth->alpha_reference != 0.f ||
            mesh.soft_depth->palette_terminal != (spark ? .5f : -1.f) || texture.srgb ||
            texture.width != 64 || texture.height != 64 ||
            mesh.texcoords.front() != std::array{0.f, 0.f} || mesh.texcoords[2] != std::array{1.f, 1.f})
            throw std::runtime_error("Inspiration lost its authored spark palette or texture");
    }
    for (uint32_t cell = 0; cell < 6; ++cell) {
        const auto laugh = reactions.decode("Mnp_Laugh", cell, 0);
        const auto& mesh = laugh.meshes.at(0);
        const auto& atlas = laugh.textures.at(mesh.texture.value());
        const float left = cell < 3 ? 0.f : 1.f;
        const uint32_t row = cell % 3;
        if (!mesh.alpha_blend || !mesh.soft_depth || !mesh.soft_depth->optical_density ||
            mesh.soft_depth->fade_range != .5f || mesh.soft_depth->alpha_reference != 0.f ||
            atlas.width != 128 || atlas.height != 225 ||
            mesh.texcoords.front() != std::array{left, float(row) / 3} ||
            mesh.texcoords[2] != std::array{1.f - left, float(row + 1) / 3})
            throw std::runtime_error("Laughing lost its authored mirror, atlas cell or particle opacity program");
    }
    struct Shell { const char* archive; uint32_t bones, shape; float range; };
    constexpr Shell fixtures[]{{"NpcSpGstB", 34, 1, 1.f}, {"NpcSpBoc", 71, 5, .5f}};
    for (const auto& fixture : fixtures) {
        const native_scene::GameAssetArchive actor(romfs, fixture.archive);
        const auto shell = actor.actor_section({ActorAssetKind::body, fixture.bones, fixture.shape});
        if (!shell || shell->model.scene.meshes.size() != 1)
            throw std::runtime_error("The original soft mesh could not be decoded for " + std::string(fixture.archive));
        const auto& mesh = shell->model.scene.meshes.front();
        if (!mesh.texture || !mesh.alpha_blend || mesh.alpha_cutoff || !mesh.soft_depth || mesh.soft_depth->optical_density ||
            mesh.soft_depth->fade_range != fixture.range || mesh.soft_depth->alpha_reference != 0.f)
            throw std::runtime_error("The original soft mesh depth fade was lost for " + std::string(fixture.archive));
        const auto& color = shell->model.scene.textures.at(*mesh.texture).rgba;
        for (size_t i = 3; i < color.size(); i += 4)
            if (color[i] != 255) throw std::runtime_error("The soft mesh alpha should come from depth fade");
    }
}

void check_room_environment(const std::filesystem::path& romfs) {
    using namespace native_scene;
    const GameAssetArchive room(romfs, room_environment::archive);
    const GameAssetArchive studio(romfs, room_environment::studio);
    for (uint32_t first = 0; first < room_environment::texture_count; first += 4) {
        const uint32_t binding = first | ((first + 1) << 8) | ((first + 2) << 16) | ((first + 3) << 24);
        const auto scene = studio.environment_backdrop(room, binding);
        if (scene.meshes.size() != 1 || !scene.meshes.front().room_environment ||
            scene.meshes.front().indices.size() != 6 || scene.textures.size() != 1)
            throw std::runtime_error("The studio environment lost its two authored backdrop triangles");
        const auto& atlas = scene.textures.front();
        if (atlas.width != 1024 || atlas.height != 512 || !atlas.srgb || !atlas.clamp)
            throw std::runtime_error("The studio environment atlas changed its filtering or dimensions");
        for (uint32_t slot = 0; slot < 4; ++slot) {
            const auto index = static_cast<uint8_t>(first + slot);
            const auto name = room_environment::texture_name(index);
            if (room_environment::texture_index(name) != index)
                throw std::runtime_error("The studio environment lost an original weather variant");
            const auto repeated = studio.environment_backdrop(room, uint32_t(index) * 0x01010101u);
            const auto& image = repeated.textures.front();
            const auto half_width = atlas.width / 2;
            const auto half_height = atlas.height / 2;
            for (uint32_t y = 0; y < half_height; ++y) {
                const auto row = y * image.width * 4;
                const auto offset = ((y + (slot / 2) * half_height) * atlas.width + (slot % 2) * half_width) * 4;
                if (!std::equal(image.rgba.begin() + row, image.rgba.begin() + row + half_width * 4,
                                atlas.rgba.begin() + offset))
                    throw std::runtime_error("An original weather image was placed in the wrong atlas region");
            }
        }
    }
    const auto shell = room.environment_backdrop(room, 0);
    if (!shell.meshes.front().room_environment || shell.meshes.front().texcoords.size() != 4)
        throw std::runtime_error("The residential environment lost its authored UVs");
}

void check_television_program(const std::filesystem::path& romfs) {
    using namespace native_scene;
    const GameAssetArchive program(romfs, "FtrTVProgramVariety");
    if (!program.television_program_signature(4) || program.television_program_signature(3) ||
        program.television_program_signature(5))
        throw std::runtime_error("The original broadcast lost its exact texture-frame count");
    const GameAssetArchive cabinet(romfs, "FtrTV50inch");
    const auto television = cabinet.television(program, 4, 2, {"FtrTV50inchReBody1"});
    if (!television || television->scene.meshes.size() != 2 || television->scene.meshes[0].surface_emission ||
        !television->scene.meshes[1].surface_emission || television->scene.meshes[1].surface_emission->shape != 1)
        throw std::runtime_error("The original broadcast was not bound to the authored television screen");
    const auto& screen = *television->scene.meshes[1].surface_emission;
    const auto& atlas = television->scene.textures.at(screen.texture);
    using namespace television_program;
    if (!atlas.srgb || !atlas.clamp || atlas.width != 4 * stride || atlas.height != height ||
        screen.uv_transform != frame_uv(0, 4))
        throw std::runtime_error("The original broadcast atlas lost its screen sampling transform");
    bool differs = false;
    for (uint32_t y = 0; y < height; ++y) {
        const auto row = atlas.rgba.begin() + y * atlas.width * 4;
        differs |= !std::equal(row, row + stride * 4, row + stride * 4);
        for (uint32_t frame = 0; frame < 4; ++frame) {
            const auto cell = row + frame * stride * 4;
            if (!std::equal(cell, cell + 4, cell + 4) ||
                !std::equal(cell + (stride - 2) * 4, cell + (stride - 1) * 4, cell + (stride - 1) * 4))
                throw std::runtime_error("The television frame edge can sample its neighboring frame");
        }
    }
    if (!differs) throw std::runtime_error("The television atlas lost the authored frame animation");
}

void check_shore_contact_receivers() {
    using namespace native_scene;
    Scene shore;
    Mesh ocean;
    ocean.positions = {{0, -5, 0}, {40, -5, 0}, {0, -5, 40}};
    ocean.indices = {0, 1, 2};
    ocean.water = WaterSurface::ocean;
    Mesh land;
    land.positions = {{0, 0, 0}, {20, 20, 0}, {0, 0, 20}};
    land.indices = {0, 1, 2};
    Mesh seabed = land;
    seabed.seabed = true;
    shore.meshes = {ocean, land, seabed};
    shore.instances = {{0, {}, {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0}},
                       {1, {}, {0, 0, -1, 20, 0, 1, 0, 2, 1, 0, 0, 0}},
                       {2, {}, {1, 0, 0, 0, 0, 1, 0, 20, 0, 0, 1, 0}}};
    const ShoreContactReceivers receivers(shore);
    const auto wet = receivers.at(2, 6, true);
    const auto dry = receivers.at(16, 8, false);
    const auto edge = receivers.at(30, 10, true);
    if (!wet || !wet->water || wet->height != -5.f || !dry || dry->water || dry->height != 10.f ||
        receivers.at(16, 8, true) || !edge || edge->height != -5.f || receivers.at(-1, 0, false))
        throw std::runtime_error("Shore contact receiver lost the upper surface or a transformed slope");
}

void check_shoreline_seabed(const std::filesystem::path& romfs) {
    native_scene::ShorelineAcres acres{};
    acres[0] = 289;  // FldOutMidSea00
    acres[1] = 40;   // FldOutSRiver00
    acres[2] = 51;   // FldOutSeaS00
    const native_scene::GameShoreline shoreline(romfs);
    const auto scene = shoreline.compose(acres);
    if (std::ranges::count_if(scene.meshes, &native_scene::Mesh::seabed) != 5)
        throw std::runtime_error("The shoreline lost an authored seabed or underside");
    const auto seam = std::ranges::find(scene.meshes, native_scene::WaterSurface::ocean_translucent,
                                        &native_scene::Mesh::water);
    if (seam == scene.meshes.end() || !native_scene::valid_vertex_coverage(*seam) ||
        !std::ranges::any_of(seam->vertex_coverage, [](float value) { return value > 0.f && value < 1.f; }) ||
        std::ranges::find(scene.meshes, native_scene::WaterSurface::ocean, &native_scene::Mesh::water) == scene.meshes.end())
        throw std::runtime_error("The river mouth lost its authored translucent seam or opaque ocean");
    if (!scene.ocean_normal_maps || (*scene.ocean_normal_maps)[0] == (*scene.ocean_normal_maps)[1])
        throw std::runtime_error("The ocean lost its two authored wave maps");
    for (const auto index : *scene.ocean_normal_maps) {
        const auto& map = scene.textures.at(index);
        if (!map.bc5_signed || map.clamp || map.clamp_v || map.width != 128 || map.height != 128 ||
            map.lower_mips.size() != 7 || !native_scene::valid_texture_mips(map))
            throw std::runtime_error("An authored ocean normal lost its native format, repeat sampler, or mip chain");
    }
    if (!scene.ocean_base_wave || !scene.ocean_base_wave->clip || !scene.ocean_base_wave->clip->translate_v[2])
        throw std::runtime_error("The ocean lost its authored base wave animation");
    const auto& base = *scene.ocean_base_wave;
    const auto& normal = scene.textures.at(base.textures[0]);
    const auto& indirect = scene.textures.at(base.textures[1]);
    if (normal.width != 256 || normal.height != 256 || normal.lower_mips.size() != 8 ||
        indirect.width != 64 || indirect.height != 64 || indirect.lower_mips.size() != 6 ||
        !std::ranges::all_of(std::array{&normal, &indirect}, [](const auto* map) {
            return map->bc5_signed && !map->clamp && !map->clamp_v && native_scene::valid_texture_mips(*map);
        }) || base.clip->translate_v[2]->sample(15) == base.clip->translate_v[2]->sample(150))
        throw std::runtime_error("The authored ocean base texture or scroll was lost");
    for (const auto& mesh : scene.meshes) {
        if (native_scene::ocean_surface(mesh.water) &&
            (mesh.texcoords.size() != mesh.positions.size() || mesh.vertex_coverage.size() != mesh.positions.size()))
            throw std::runtime_error("The native ocean lost its original UV or base weight");
        if (!mesh.seabed) continue;
        if (!mesh.texture || *mesh.texture >= scene.textures.size() || !mesh.front_faces_only ||
            mesh.alpha_cutoff != 0.f || mesh.vertex_coverage.size() != mesh.positions.size())
            throw std::runtime_error("An authored seabed lost its texture or facing");
        const auto& mask = scene.textures[*mesh.texture];
        if (mask.width != 128 || mask.height != 128)
            throw std::runtime_error("The shoreline admitted the wrong seabed mask");
    }
}

void check_inland_river_surface(const std::filesystem::path& romfs) {
    const auto material = native_scene::GameAssetArchive(romfs, "WaterModel").inland_river_surface();
    const auto& [choppy, coarse] = material.normals;
    if (choppy.width != 128 || choppy.height != 128 || choppy.lower_mips.size() != 7 ||
        coarse.width != 256 || coarse.height != 256 || coarse.lower_mips.size() != 8)
        throw std::runtime_error("Inland river normal bindings lost their authored extents or mips");
    for (const auto* image : {&choppy, &coarse}) {
        if (image->clamp || image->clamp_v || image->repeat_v || image->srgb || !image->bc5_signed ||
            !native_scene::valid_texture_mips(*image))
            throw std::runtime_error("Inland river normals lost their repeating signed layout");
    }
    if (material.transmission != std::array{.4f, .6f, 1.f} ||
        material.day_fog != std::array{.05f, .08f, .12f} ||
        material.night_fog != std::array{0.f, .006f, .02f} ||
        material.fog_start != 10.f || material.fog_end != 50.f || material.fog_alpha != 1.f)
        throw std::runtime_error("Inland river transmission differs from the original material");
}

void check_riverbed(const std::filesystem::path& romfs) {
    using namespace native_scene;
    const GameAssetArchive river(romfs, "FldUnitRiver"), field(romfs, "FldUnit");
    struct Fixture {
        std::string_view model, shape;
        size_t vertices, indices;
        std::array<float, 2> uv;
        std::array<uint8_t, 4> color;
    };
    constexpr Fixture fixtures[]{
        {"River0A_0", "RiverAC__mRiver", 102, 372, {0.f, 1.3994140625f}, {128, 25, 0, 255}},
        {"River8A_0", "River__mRiver", 4, 6, {64.f / 255.f, 191.f / 255.f}, {0, 0, 0, 255}},
    };
    for (const auto& fixture : fixtures) {
        const auto scene = river.riverbed(fixture.model, fixture.shape, field);
        if (!scene || scene->meshes.size() != 1 || scene->textures.size() != 5)
            throw std::runtime_error("Original riverbed geometry or maps are missing");
        const auto& mesh = scene->meshes.front();
        if (!mesh.riverbed || mesh.texture != 0 || mesh.alpha_blend || mesh.water != WaterSurface::none ||
            mesh.positions.size() != fixture.vertices || mesh.indices.size() != fixture.indices ||
            mesh.texcoords.size() != fixture.vertices || mesh.texcoords.front() != fixture.uv ||
            mesh.vertex_colors.size() != fixture.vertices || mesh.vertex_colors.front() != fixture.color ||
            mesh.surface_normals.size() != fixture.vertices || mesh.surface_tangents.size() != fixture.vertices)
            throw std::runtime_error("Original opaque riverbed vertex inputs changed");

        const auto& material = *mesh.riverbed;
        constexpr std::array<std::array<float, 4>, 2> bed_uv{{{2, 0, 0, 0}, {0, 2, -1, 0}}};
        constexpr std::array<std::array<float, 4>, 2> gray_uv{{
            {.2819078f, .1026060f, -.0422569f, 0.f}, {-.1026060f, .2819078f, .7603491f, 0.f},
        }};
        if (std::array{material.normal, material.mix, material.bed, material.gray} != std::array{1u, 2u, 3u, 4u} ||
            material.tint != std::array{.01f, .06f, .06f} || material.roughness != .8f || material.bed_uv != bed_uv)
            throw std::runtime_error("Original riverbed material routing changed");
        for (size_t i = 0; i < gray_uv.size(); ++i)
            for (size_t j = 0; j < gray_uv[i].size(); ++j)
                if (std::abs(material.gray_uv[i][j] - gray_uv[i][j]) > 1e-6f)
                    throw std::runtime_error("Original riverbed grayscale transform changed");

        const auto& albedo = scene->textures[0];
        const auto& normal = scene->textures[material.normal];
        const auto& mix = scene->textures[material.mix];
        const auto& bed = scene->textures[material.bed];
        const auto& gray = scene->textures[material.gray];
        if (!albedo.bc1 || !albedo.srgb || !normal.bc5_signed || normal.srgb || !mix.bc1 || mix.srgb ||
            texture_block_bytes(bed) || bed.srgb || !gray.bc4 || gray.srgb)
            throw std::runtime_error("Original riverbed texture formats changed");
        for (const auto* image : {&albedo, &normal, &mix, &bed, &gray}) {
            const bool main_map = image == &albedo || image == &normal || image == &mix;
            const size_t lower_mips = main_map ? 9 : image == &gray ? 7 : 0;
            if (image->width != (main_map ? 512u : 128u) || image->height != 128 ||
                image->lower_mips.size() != lower_mips || !image->anisotropic_4x || !valid_texture_mips(*image))
                throw std::runtime_error("Original riverbed texture extent or mip chain changed");
        }
        if (bed.rgba[0] != bed.rgba[1] || bed.rgba[0] != bed.rgba[2] || bed.rgba[3] != 255)
            throw std::runtime_error("Original scalar riverbed map lost its RGB replication");
    }
    if (river.riverbed("River0A_0", "Grass__mGrass", field) ||
        river.riverbed("River0A_0", "RiverAC__mRiver", river))
        throw std::runtime_error("Riverbed decoder admitted unrelated terrain or texture owner");
}

void check_waterfall(const std::filesystem::path& romfs) {
    using namespace native_scene;
    struct Fixture {
        std::string_view model, shape;
        std::array<float, 2> uv;
        std::array<uint8_t, 4> vertex_color;
    };
    constexpr Fixture fixtures[]{
        {"Fall100_0", "Water_100__mWaterfall", {-1.75f, .861328125f}, {255, 255, 255, 255}},
        {"Fall204_0", "Water_204__mWaterfall", {0, -.88552507f}, {6, 26, 0, 230}},
        {"Fall403_0", "Water_403__mWaterfall", {0, 1}, {255, 255, 255, 0}},
    };
    constexpr std::array<std::array<float, 4>, 3> transforms{{
        {1, .23f, -.5f, .77f}, {1, .5f, 0, .5f}, {-1, -.25f, 1, 1},
    }};
    constexpr std::array<float, 4> optics{-.05f, -.2f, .07f, .015f};
    constexpr std::array<float, 4> tone{.8f, -.17f, 1.14f, 1.8f};
    constexpr std::array<float, 4> deep_color{.005f, .02f, .05f, 1.f};
    constexpr std::array<float, 4> edge_color{.01f, .15f, .2f, 1.f};
    constexpr std::array<float, 4> foam_color{.03f, .08f, .16f, 1.f};
    const GameAssetArchive source(romfs, "FldUnitFall"), field(romfs, "FldUnit");
    const auto close = [](float a, float b) { return std::abs(a - b) < 1e-6f; };
    for (const auto& fixture : fixtures) {
        const auto section = std::string(fixture.model) + "/" + std::string(fixture.shape);
        const auto result = source.waterfall(fixture.model, fixture.shape, field);
        if (!result || result->meshes.size() != 1 || result->textures.size() != 3)
            throw std::runtime_error("Missing original waterfall geometry or texture bindings for " + section);
        const auto plain = source.mesh(fixture.model, fixture.shape, false);
        const auto& mesh = result->meshes.front();
        if (!mesh.waterfall || !mesh.alpha_blend || !mesh.front_faces_only || mesh.casts_directional_shadow ||
            mesh.water != WaterSurface::none || !valid_vertex_coverage(mesh))
            throw std::runtime_error("Wrong waterfall drawing state for " + section);
        if (mesh.positions != plain.positions || mesh.indices != plain.indices ||
            mesh.surface_normals.size() != mesh.positions.size() || mesh.surface_tangents.size() != mesh.positions.size())
            throw std::runtime_error("Waterfall lost its original geometry for " + section);
        if (mesh.texcoords.size() != mesh.positions.size() || mesh.vertex_colors.size() != mesh.positions.size())
            throw std::runtime_error("Waterfall lost its original UV coordinates or vertex colors for " + section);
        const auto& uv = mesh.texcoords.front();
        const auto& color = mesh.vertex_colors.front();
        if (!std::ranges::equal(uv, fixture.uv, close))
            throw std::runtime_error("Wrong original waterfall UV for " + section + " (" +
                std::to_string(uv[0]) + ", " + std::to_string(uv[1]) + ")");
        if (color != fixture.vertex_color)
            throw std::runtime_error("Wrong original waterfall color for " + section + " (" +
                std::to_string(color[0]) + ", " + std::to_string(color[1]) + ", " +
                std::to_string(color[2]) + ", " + std::to_string(color[3]) + ")");
        const auto& water = *mesh.waterfall;
        if (mesh.texture != 0 || water.normal != 1 || water.specular != 2 ||
            !std::ranges::equal(water.optics, optics, close) || !std::ranges::equal(water.tone, tone, close) ||
            !std::ranges::equal(water.deep_color, deep_color, close) ||
            !std::ranges::equal(water.edge_color, edge_color, close) ||
            !std::ranges::equal(water.foam_color, foam_color, close))
            throw std::runtime_error("Incorrect authored waterfall sampler or optical controls");
        for (size_t i = 0; i < transforms.size(); ++i)
            if (!std::ranges::equal(water.uv[i], transforms[i], close))
                throw std::runtime_error("Waterfall lost an authored texture transform");
        size_t bytes = 0;
        for (size_t i = 0; i < result->textures.size(); ++i) {
            const auto& texture = result->textures[i];
            const bool signed_normal = i == water.normal;
            if (texture.width != 128 || texture.height != 128 || texture.lower_mips.size() != 7 ||
                texture.bc5_signed != signed_normal || texture.bc4 == signed_normal || texture.srgb ||
                texture.clamp || texture.repeat_v || texture.clamp_v || !texture.anisotropic_4x ||
                !valid_texture_mips(texture))
                throw std::runtime_error("Waterfall lost the original packed formats, mip levels, or sampler state");
            bytes += texture_storage_bytes(texture);
        }
        if (bytes != 43'744) throw std::runtime_error("Unexpected waterfall texture storage");
    }
    if (source.waterfall(fixtures[0].model, "River__mRiver2Cliff", field))
        throw std::runtime_error("The waterfall decoder admitted a neighboring cliff");
}

void check_shoreline_foam(const std::filesystem::path& romfs) {
    using namespace native_scene;
    ShorelineAcres acres{};
    acres[0] = 277;  // FldOutCenterIsland01, regular white, wave and a shape without UV1.
    acres[1] = 41;   // FldOutSAirPortLeft00, white foam without field-wave deformation.
    acres[2] = 297;  // FldOutSBridgeSP01, white foam around the stone bridge.
    const GameShoreline shoreline(romfs);
    const auto scene = shoreline.compose(acres);
    const auto close = [](float a, float b) { return std::abs(a - b) < 1e-5f; };
    const auto texture = [&](std::optional<uint32_t> index, uint32_t size) -> const Texture& {
        if (!index || *index >= scene.textures.size()) throw std::runtime_error("Missing shoreline foam texture");
        const auto& image = scene.textures[*index];
        if (image.width != size || image.height != size || image.lower_mips.size() + 1 != std::bit_width(size) ||
            !valid_texture_mips(image) || image.rgba.size() != texture_payload_bytes(image))
            throw std::runtime_error("Invalid authored shoreline foam mip chain");
        return image;
    };
    bool white = false, still = false, wave = false, missing_uv1 = false;
    for (const auto& mesh : scene.meshes) {
        if (!mesh.shoreline_foam) continue;
        if (!mesh.alpha_blend || !mesh.front_faces_only || mesh.casts_directional_shadow ||
            !valid_vertex_coverage(mesh) || mesh.positions.size() != mesh.shoreline_foam_vertices.size())
            throw std::runtime_error("Invalid authored shoreline foam geometry or draw state");
        const auto& foam = *mesh.shoreline_foam;
        if (!foam.clip || foam.clip->frame_count != 600.f || foam.clip->wrapped_frame(650.f) != 50.f)
            throw std::runtime_error("Missing original shoreline foam loop");
        const auto& base = texture(mesh.texture, 512);
        if (!base.bc4 || base.clamp_v != foam.wave || base.clamp)
            throw std::runtime_error("Wrong shoreline foam base format or address mode");
        if (foam.wave) {
            wave = true;
            const auto& normal = texture(foam.normal, 64);
            const auto& indirect = texture(foam.indirection, 128);
            const auto& origin = texture(foam.origin, 256);
            const auto& v_scale = mesh.shoreline_foam_vertices.front().origin_uv_and_indirect_scale;
            if (!normal.bc5_signed || !origin.bc4 || indirect.bc4 || mesh.rigid_wave)
                throw std::runtime_error("Wrong original wave foam texture format or field deformation");
            if (!close(v_scale[2], .1f) || !close(v_scale[3], .008f) || foam.factors[3] != 10.f)
                throw std::runtime_error("Wrong original wave foam scale or factor: " + std::to_string(v_scale[2]) +
                    ", " + std::to_string(v_scale[3]) + ", " + std::to_string(foam.factors[3]));
            if (foam.clip->translate_v[0] || !foam.clip->translate_v[1] || !foam.clip->translate_v[2] ||
                !foam.clip->factor[0] || !close(foam.clip->factor[0]->sample(300.f), .96397653f))
                throw std::runtime_error("Wave foam lost its original animation");
        } else {
            white = white || !mesh.rigid_wave;
            still = still || mesh.rigid_wave;
            const auto& indirect = texture(foam.indirection, 512);
            if (foam.normal || foam.origin || indirect.bc4 || indirect.rgba[3] != 255 ||
                !close(foam.factors[0], .15f) || !close(foam.factors[2], -.11f) ||
                !foam.clip->translate_v[0] || !foam.clip->translate_v[1] || foam.clip->translate_v[2] ||
                !close(foam.clip->translate_v[0]->sample(300.f), .56598473f))
                throw std::runtime_error("White foam lost its original blend inputs or animation");
            missing_uv1 = missing_uv1 || std::ranges::all_of(mesh.shoreline_foam_vertices, [](const auto& vertex) {
                const auto& uv = vertex.indirection_uv_and_blend;
                return uv[0] == 0.f && uv[1] == .5f;
            });
        }
    }
    if (!white || !still || !wave || !missing_uv1)
        throw std::runtime_error("The shoreline lost an authored foam variant or its generic UV fallback");
    const auto map = shoreline.minimap(acres);
    if (std::ranges::any_of(map.scene.meshes, [](const Mesh& mesh) { return mesh.shoreline_foam.has_value(); }))
        throw std::runtime_error("Animated shoreline foam leaked into minimap geometry");
}

}  // namespace

int main(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[1]) == "--tool-ring") {
        try {
            namespace ring = native_scene::tool_ring_atlas;
            const auto atlas = native_scene::read_tool_ring_atlas(argv[2]);
            if (atlas.width != ring::width || atlas.height != ring::height)
                throw std::runtime_error("Tool Ring atlas does not match the authored layout");
            for (const auto cell : {ring::cloud, ring::empty, ring::halo, ring::arrow, ring::title}) {
                unsigned lo = 255, hi = 0;
                for (unsigned y = cell.y; y < cell.y + cell.height; ++y)
                    for (unsigned x = cell.x; x < cell.x + cell.width; ++x) {
                        const auto value = unsigned(atlas.rgba[(size_t(y) * atlas.width + x) * 4 + 3]);
                        lo = std::min(lo, value);
                        hi = std::max(hi, value);
                    }
                if (lo == hi) throw std::runtime_error("Tool Ring atlas lost an authored opacity mask");
            }
            std::cout << "Tool Ring artwork decoded from the original game files\n";
            return 0;
        } catch (const std::exception& error) {
            std::cerr << error.what() << '\n';
            return 1;
        }
    }
    if (argc == 3 && std::string_view(argv[1]) == "--camera-guide") {
        try {
            check_camera_guide_art(argv[2]);
            std::cout << "Camera guide artwork decoded from the original game files\n";
            return 0;
        } catch (const std::exception& error) {
            std::cerr << error.what() << '\n';
            return 1;
        }
    }
    if (argc == 3 && std::string_view(argv[1]) == "--software-keyboard") {
        try {
            check_software_keyboard_art(argv[2]);
            std::cout << "Software keyboard artwork decoded from the original archives\n";
            return 0;
        } catch (const std::exception& error) {
            std::cerr << error.what() << '\n';
            return 1;
        }
    }
    if (argc == 3 && std::string_view(argv[1]) == "--passport") {
        try {
            check_passport_art(argv[2]);
            std::cout << "Passport artwork decoded from the original archives\n";
            return 0;
        } catch (const std::exception& error) {
            std::cerr << error.what() << '\n';
            return 1;
        }
    }
    if (argc == 3 && std::string_view(argv[1]) == "--nook-miles") {
        try {
            check_nook_miles_art(argv[2]);
            std::cout << "Nook Miles artwork decoded from the original archives\n";
            return 0;
        } catch (const std::exception& error) {
            std::cerr << error.what() << '\n';
            return 1;
        }
    }
    if (argc == 3 && std::string_view(argv[1]) == "--critterpedia") {
        try {
            check_critterpedia_art(argv[2]);
            std::cout << "Critterpedia artwork decoded from the original archives\n";
            return 0;
        } catch (const std::exception& error) {
            std::cerr << error.what() << '\n';
            return 1;
        }
    }
    if (argc == 3 && std::string_view(argv[1]) == "--diy-recipes") {
        try {
            check_diy_recipe_art(argv[2]);
            check_nook_phone_art(argv[2]);
            check_pocket_icon_art(argv[2]);
            std::cout << "DIY Recipes artwork decoded from the original archives\n";
            return 0;
        } catch (const std::exception& error) {
            std::cerr << error.what() << '\n';
            return 1;
        }
    }
    if (argc == 3 && std::string_view(argv[1]) == "--full-map") {
        try {
            check_full_map_art(argv[2]);
            std::cout << "Full island map artwork decoded from the original archives\n";
            return 0;
        } catch (const std::exception& error) {
            std::cerr << error.what() << '\n';
            return 1;
        }
    }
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
            check_full_map_art(argv[1]);
            check_diy_recipe_art(argv[1]);
            check_nook_phone_art(argv[1]);
            check_nook_miles_art(argv[1]);
            check_critterpedia_art(argv[1]);
            check_wardrobe_pattern(argv[1]);
            check_park_surface_inputs(argv[1]);
            check_park_facade_admission(argv[1]);
            check_field_albedo_mips(argv[1]);
            check_world_structure_albedo_mips(argv[1]);
            check_common_park_exteriors(argv[1]);
            check_museum_room_color_pass(argv[1]);
            check_museum_lobby_materials(argv[1]);
            check_room_projection_texture(argv[1]);
            check_greenhouse_grass(argv[1]);
            check_museum_water(argv[1]);
            check_common_park_furniture(argv[1]);
            check_skinned_park_furniture(argv[1]);
            check_park_equipment_admission(argv[1]);
            check_held_umbrellas(argv[1]);
            check_park_masked_garments(argv[1]);
            check_park_plaza_admission(argv[1]);
            check_original_mesh_bounds(argv[1]);
            check_shared_world_archive_cache(argv[1]);
            check_probe_terrain(argv[1]);
            check_chimney_smoke(argv[1]);
            check_lit_field_billboards(argv[1]);
            check_fishing_particles(argv[1]);
            check_rain_streak(argv[1]);
            check_surface_splash(argv[1]);
            check_reaction_list_atlas(argv[1]);
            check_pocket_artwork(argv[1]);
            check_resident_preload(argv[1]);
            check_signed_resident_faces(argv[1]);
            check_surface_emission(argv[1]);
            check_room_environment(argv[1]);
            check_television_program(argv[1]);
            check_furniture_emission(argv[1]);
            check_festive_bulb_emission(argv[1]);
            check_bulletin_board_surfaces(argv[1]);
            check_bulletin_birds(argv[1]);
            check_wild_insects(argv[1]);
            check_seasonal_collectibles(argv[1]);
            check_wisp_shells(argv[1]);
            check_snowballs(argv[1]);
            check_feather_palette(argv[1]);
            check_diving_creatures(argv[1]);
            check_shore_contact_receivers();
            check_shoreline_seabed(argv[1]);
            check_shoreline_foam(argv[1]);
            check_inland_river_surface(argv[1]);
            check_riverbed(argv[1]);
            check_waterfall(argv[1]);
            check_swimming_fish(argv[1]);
            check_caught_fish(argv[1]);
            check_resident_services_decorations(argv[1]);
            check_aquarium(argv[1]);
            check_insect_cages(argv[1]);
            check_furniture_view_glass(argv[1]);
            check_furnishing_admission(argv[1]);
            check_directional_caster_assets(argv[1]);
            check_foliage_shadow_masks(argv[1]);
            check_room_finish_sampling(argv[1]);
            check_room_probe_black_vr(argv[1]);
            check_home_room_probe_surfaces(argv[1]);
            check_home_room_probe_shell(argv[1]);
            check_furniture_cutouts(argv[1]);
            check_furniture_uvs(argv[1]);
            check_bells_art(argv[1]);
            check_actor_cap_visibility(argv[1]);
            check_clothing_display_mips(argv[1]);
            check_clothing_display_opacity(argv[1]);
            check_park_villager_outfits(argv[1]);
            check_park_actor_attachments(argv[1]);
            check_actor_mix_alpha(argv[1]);
            check_joy_materials(argv[1]);
            check_soft_depth_materials(argv[1]);
            check_cheering(argv[1]);
            check_excited_sparkle(argv[1]);
            check_furnishing_water(argv[1]);
            check_house_entrance(argv[1]);
            check_stucco_house_wall(argv[1]);
            check_tiled_house_roof(argv[1]);
            check_house_snow(argv[1]);
            check_construction_snow(argv[1]);
            check_winter_plants(argv[1]);
            check_house_curtain(argv[1]);
            check_house_window(argv[1]);
            check_fence_snow(argv[1]);
            check_tree_fruit(argv[1]);
            check_harvested_produce(argv[1]);
            check_rooted_crops(argv[1]);
            check_interactive_trees(argv[1]);
            check_park_clouds(argv[1]);
            check_vr_moon(argv[1]);
            check_door_ornaments(argv[1]);
        } catch (const std::exception& error) {
            std::cerr << error.what() << '\n';
            return 1;
        }
    }
    return 0;
}
