#pragma once

#include "../live_assets_channel.h"
#include "../field_excavation.h"
#include "../tree_fruits.h"
#include "../harvested_produce.h"

#include <atomic>
#include <cstdlib>
#include <cstdio>
#include <map>
#include <mutex>
#include <set>

namespace native_furniture_source {

using native_scene::asset_channel::Asset;
using native_scene::asset_channel::Registry;
using native_scene::asset_channel::VillagerMouthBindings;

inline bool enabled() {
    static const bool active = [] {
        const auto* value = std::getenv("NX_NATIVE_SCENE_FURNITURE");
        const auto* channel = _wgetenv(L"NX_NATIVE_SCENE_CHANNEL");
        return value && std::string_view(value) == "1" && channel && *channel;
    }();
    return active;
}

struct Archives {
    bool base{};
    std::set<std::string, std::less<>> body, fabric, locales;
};
inline std::mutex lock;
inline std::map<std::string, Archives, std::less<>> opened;
inline std::atomic<uint64_t> outfit_epoch{};
inline std::atomic<uint64_t> remake_epoch{};
inline std::atomic<uint64_t> television_program_epoch{};
inline std::optional<uint32_t> enroll(const Asset& request);

inline bool field_model(std::string_view name) {
    constexpr std::array<std::string_view, 4> families{"Strc", "Bridge", "Slope", "Plaza"};
    return native_scene::field_model_visibility(name) ||
           std::ranges::any_of(families, [&](auto prefix) { return name.starts_with(prefix); });
}

inline bool facility_model(std::string_view name) {
    return name.starts_with("Idr") && name.size() > 3;
}

inline bool stream_field() {
    static const bool requested = [] {
        const auto* setting = std::getenv("NX_NATIVE_SCENE_STREAM_FIELD_PROPS");
        return setting && std::string_view(setting) == "1" && enabled();
    }();
    return requested;
}

inline bool stream_facilities() {
    static const bool requested = [] {
        const auto* setting = std::getenv("NX_NATIVE_SCENE_STREAM_FACILITIES");
        return setting && std::string_view(setting) == "1" && enabled();
    }();
    return requested;
}

inline bool stream_rooms() {
    static const bool requested = [] {
        const auto* setting = std::getenv("NX_NATIVE_SCENE_STREAM_ROOMS");
        return setting && std::string_view(setting) == "1" && enabled();
    }();
    return requested;
}

inline std::array<std::array<char, 64>, 2> opened_face_textures;

inline bool reaction_particles_enabled() {
    static const bool requested = [] {
        const auto* setting = std::getenv("NX_NATIVE_SCENE_REACTION_PARTICLES");
        return setting && std::string_view(setting) == "1" && enabled();
    }();
    return requested;
}

inline std::optional<uint32_t> reaction_reference(std::string_view name, uint32_t material, uint64_t texture = 0) {
    Asset request;
    request.kind = native_scene::asset_channel::Kind::reaction_particle;
    request.bone_count = 1;
    request.item_id = material;
    request.body_digest = texture;
    Asset::assign(request.archive, "Park_Static");
    Asset::assign(request.model, name);
    std::lock_guard guard(lock);
    return enroll(request);
}

inline std::optional<uint32_t> flame_reference(const native_scene::furnishing_flame::Effect& effect) {
    Asset request;
    request.kind = native_scene::asset_channel::Kind::fireplace;
    request.bone_count = 1;
    Asset::assign(request.archive, "Park_Static");
    Asset::assign(request.model, effect.name);
    std::lock_guard guard(lock);
    return enroll(request);
}

inline std::optional<uint32_t> fence_snow_reference(std::string_view archive, std::string_view model) {
    if (!enabled()) return {};
    Asset request;
    request.kind = native_scene::asset_channel::Kind::fence_snow;
    request.bone_count = 1;
    Asset::assign(request.archive, archive);
    Asset::assign(request.model, model);
    std::lock_guard guard(lock);
    return enroll(request);
}

inline std::optional<uint32_t> winter_plant_reference(std::string_view model) {
    const auto family = native_scene::winter_plant_family(model);
    if (!enabled() || family.empty()) return {};
    static std::map<std::string, uint32_t, std::less<>> registered;
    std::lock_guard guard(lock);
    if (const auto found = registered.find(model); found != registered.end()) return found->second;
    Asset request;
    request.kind = native_scene::asset_channel::Kind::winter_plant;
    request.bone_count = 1;
    if (!Asset::assign(request.archive, std::string(family) + "Snow") || !Asset::assign(request.model, model)) return {};
    const auto reference = enroll(request);
    if (reference) registered.emplace(model, *reference);
    return reference;
}

inline std::optional<uint32_t> world_item_reference(std::string_view model) {
    if (!enabled() || !(native_scene::tree_fruit_model(model) || native_scene::harvested_produce_model(model))) return {};
    static std::map<std::string, uint32_t, std::less<>> registered;
    std::lock_guard guard(lock);
    if (const auto found = registered.find(model); found != registered.end()) return found->second;
    Asset request;
    request.kind = native_scene::asset_channel::Kind::field;
    request.bone_count = 1;
    Asset::assign(request.archive, model);
    request.model = request.archive;
    const auto mesh = enroll(request);
    if (mesh) registered.emplace(model, *mesh);
    return mesh;
}

inline std::optional<uint32_t> crop_reference(std::string_view model) {
    const auto archive = native_scene::rooted_crop_archive(model);
    if (!enabled() || archive.empty()) return {};
    static std::map<std::string, uint32_t, std::less<>> registered;
    std::lock_guard guard(lock);
    if (const auto found = registered.find(model); found != registered.end()) return found->second;
    Asset request;
    request.kind = native_scene::asset_channel::Kind::rooted_crop;
    request.bone_count = 1;
    if (!Asset::assign(request.archive, archive) || !Asset::assign(request.model, model)) return {};
    const auto mesh = enroll(request);
    if (mesh) registered.emplace(model, *mesh);
    return mesh;
}

inline std::optional<uint32_t> excavation_reference(std::string_view model) {
    const auto archive = native_scene::field_excavation::archive(model);
    if (!enabled() || archive.empty()) return {};
    static std::map<std::string, uint32_t, std::less<>> registered;
    std::lock_guard guard(lock);
    if (const auto found = registered.find(model); found != registered.end()) return found->second;
    Asset request;
    request.kind = native_scene::asset_channel::Kind::field;
    request.bone_count = 1;
    if (!Asset::assign(request.archive, archive) || !Asset::assign(request.model, model)) return {};
    const auto mesh = enroll(request);
    if (mesh) registered.emplace(model, *mesh);
    return mesh;
}

inline void opened_archive(std::string_view path, uint32_t source = 0) {
    constexpr std::string_view prefix = "content:/Model/";
    constexpr std::string_view suffix = ".Nin_NX_NVN.zs";
    if (!enabled()) return;
    if (path == "content:/Effect/Park_Static.Nin_NX_NVN.szs") {
        reaction_reference(native_scene::chimney_smoke::name, 0);
        for (const auto& profile : native_scene::field_bursts::profiles) reaction_reference(profile.name, 0);
        for (const auto& effect : native_scene::shovel_contact::effects) reaction_reference(effect.name, 0);
        for (const auto& material : native_scene::shovel_opening::materials)
            reaction_reference(material.name, material.slot);
        reaction_reference(native_scene::watering_particles::name, 0);
        reaction_reference(native_scene::watering_particles::damp_name, 0);
        reaction_reference(native_scene::watering_particles::damp_name, 1);
        reaction_reference(native_scene::watering_particles::special_damp_name, 1);
        reaction_reference(native_scene::watering_particles::water_splash_name, 0);
        reaction_reference(native_scene::watering_particles::water_splash_name, 1);
        reaction_reference(native_scene::rain_weather::name, 0);
        reaction_reference("Env_RainSplash", 0);
        reaction_reference(native_scene::reaction_particles::festivale_paper, 0);
        for (const auto& effect : native_scene::tree_leaf_particles::effects)
            reaction_reference(effect.name, 0);
        for (const auto& family : native_scene::flower_contact::families)
            reaction_reference(family.asset, 0);
        for (const auto& effect : native_scene::river_ripples::effects)
            for (uint32_t layer = 0; layer < effect.layer_count(); ++layer)
                reaction_reference(effect.name, layer);
        for (const auto& effect : native_scene::swimming_wake::effects)
            for (uint32_t layer = 0; layer < effect.count; ++layer)
                reaction_reference(effect.name, layer);
        for (const auto& effect : native_scene::furnishing_flow::effects)
            for (uint32_t material = 0; material < native_scene::furnishing_flow::material_count; ++material)
                 if (effect.supports(material)) reaction_reference(effect.name, material);
        for (const auto& effect : native_scene::reaction_particles::effects)
            if (native_scene::reaction_particles::fishing_ordinal(effect.ordinal) || reaction_particles_enabled())
                for (uint32_t material = 0; material < effect.material_count; ++material)
                    reaction_reference(effect.name, material);
        return;
    }
    if (!path.starts_with(prefix) || !path.ends_with(suffix)) return;
    const auto name = path.substr(prefix.size(), path.size() - prefix.size() - suffix.size());
    if (!native_scene::asset_channel::valid_name(name)) return;
    if (stream_field()) {
        const auto& trees = native_scene::interactive_trees;
        if (std::ranges::find(trees, name, &native_scene::InteractiveTree::archive) != trees.end()) {
            std::lock_guard guard(lock);
            opened[std::string(name)].base = true;
            return;
        }
        if (std::ranges::find(trees, name, &native_scene::InteractiveTree::animations) != trees.end()) {
            std::lock_guard guard(lock);
            for (const auto& tree : trees) {
                if (tree.animations != name || !opened.contains(tree.archive)) continue;
                Asset request;
                request.kind = native_scene::asset_channel::Kind::field;
                request.bone_count = tree.bones;
                Asset::assign(request.archive, tree.archive);
                Asset::assign(request.model, tree.model);
                enroll(request);
            }
            return;
        }
    }
    if (native_scene::tree_fruit_model(name) || native_scene::harvested_produce_model(name)) {
        world_item_reference(name);
        return;
    }
    if (name == native_scene::field_excavation::hole_archive) {
        excavation_reference(native_scene::field_excavation::hole_open);
        excavation_reference(native_scene::field_excavation::hole_closed);
        return;
    }
    using native_scene::asset_channel::ArchiveLoadPriority;
    const auto load_priority = native_scene::asset_channel::loading_archive_priority(name);
    if (source && (load_priority == ArchiveLoadPriority::resident || load_priority == ArchiveLoadPriority::menu ||
                   (load_priority != ArchiveLoadPriority::none && stream_rooms()))) {
        Asset cue;
        cue.kind = native_scene::asset_channel::Kind::room_archive;
        cue.item_id = source;
        Asset::assign(cue.archive, name);
        cue.model = cue.archive;
        std::lock_guard guard(lock);
        try {
            static Registry archives(_wgetenv(L"NX_NATIVE_SCENE_CHANNEL"), true,
                native_scene::asset_channel::RegistryUse::room_archives);
            archives.enroll(cue);
        } catch (const std::exception&) {
            // The placement registry still provides the normal demand-load path.
        }
    }
    if (load_priority == ArchiveLoadPriority::menu) return;
    if (name == "FtrFountain" || name == "Ftr8fairFountain") {
        const uint32_t ordinal = name == "FtrFountain" ? 446 : 448;
        for (const auto& effect : native_scene::fountain_effects::effects) {
            if (effect.ordinal != ordinal && effect.ordinal != ordinal + 1) continue;
            for (uint32_t layer = 0; layer < effect.layers.size(); ++layer)
                if (effect.supports(layer)) reaction_reference(effect.name, layer);
        }
    }
    if ((name == "NpcSpGstA" || name == "NpcSpGstB") && stream_field()) {
        // The main Wisp loads before its collectible spirits scatter around the island.
        reaction_reference(native_scene::wisp_flame::model, 0);
        Asset spirit;
        spirit.kind = native_scene::asset_channel::Kind::field;
        spirit.bone_count = 2;
        spirit.item_id = 3;
        Asset::assign(spirit.archive, native_scene::field_wisp_model);
        Asset::assign(spirit.model, native_scene::field_wisp_model);
        std::lock_guard guard(lock);
        enroll(spirit);
    }
    for (const auto& effect : native_scene::furnishing_flame::effects) {
        if (name != effect.model) continue;
        flame_reference(effect);
        if (effect.style != native_scene::furnishing_flame::Style::fireplace) {
            reaction_reference(native_scene::fire_smoke::asset, 0);
            reaction_reference(native_scene::fire_ignition::asset, 0);
        }
    }
    if (name.starts_with(native_scene::television_program::prefix)) {
        television_program_epoch.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    const bool eye = native_scene::asset_channel::face_texture_archive(name, true);
    if (eye || native_scene::asset_channel::face_texture_archive(name, false)) {
        std::lock_guard guard(lock);
        Asset::assign(opened_face_textures[eye ? 0 : 1], name);
        return;
    }
    const auto localized = native_scene::countdown_locale(name) ? native_scene::countdown_board :
        native_scene::asset_channel::localized_structure(name);
    if (!localized.empty()) {
        std::lock_guard guard(lock);
        opened[std::string(localized)].locales.emplace(name);
        return;
    }
    if (native_scene::asset_channel::outfit_texture_archive(name)) {
        Asset request;
        Asset::assign(request.archive, name);
        Asset::assign(request.model, name);
        request.kind = native_scene::asset_channel::Kind::outfit_texture;
        request.bone_count = 1;
        std::lock_guard guard(lock);
        enroll(request);
        outfit_epoch.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    if (!name.starts_with("Ftr") && !(stream_field() && field_model(name)) &&
        !(stream_facilities() && (facility_model(name) ||
          native_scene::museum_exhibits::wing(name) != native_scene::museum_exhibits::Wing::none)) &&
        !(stream_rooms() && native_scene::asset_channel::room_shell_model(name)) &&
        !native_scene::asset_channel::npc_body_model(name) &&
        !native_scene::asset_channel::npc_outfit_model(name) &&
        !native_scene::asset_channel::npc_attachment_model(name)) return;
    size_t digits = name.size();
    while (digits && name[digits-1] >= '0' && name[digits-1] <= '9') --digits;
    const auto stem = name.substr(0, digits);
    std::lock_guard guard(lock);
    if (digits < name.size() && stem.ends_with("ReBody")) {
        opened[std::string(stem.substr(0, stem.size()-6))].body.emplace(name);
        remake_epoch.fetch_add(1, std::memory_order_relaxed);
    } else if (digits < name.size() && stem.ends_with("ReFabric")) {
        opened[std::string(stem.substr(0, stem.size()-8))].fabric.emplace(name);
        remake_epoch.fetch_add(1, std::memory_order_relaxed);
    } else {
        opened[std::string(name)].base = true;
    }
}

inline std::optional<uint32_t> enroll(const Asset& request) {
    try {
        static Registry registry(_wgetenv(L"NX_NATIVE_SCENE_CHANNEL"), true);
        const auto previous = registry.size();
        const auto id = registry.enroll(request);
        if (registry.size() != previous)
            std::fprintf(stderr, "live asset requested %.*s id=%u item=%u body=%.*s fabric=%.*s hashes=%016llx/%016llx\n",
                         int(Asset::name(request.model).size()), request.model.data(), id.value() & ~native_scene::asset_channel::dynamic_bit, request.item_id,
                         int(Asset::name(request.body).size()), request.body.data(),
                         int(Asset::name(request.fabric).size()), request.fabric.data(),
                         static_cast<unsigned long long>(request.body_digest),
                         static_cast<unsigned long long>(request.fabric_digest));
        return id;
    } catch (const std::exception& error) {
        static const auto reported = std::fprintf(stderr, "live asset registry: %s\n", error.what());
        (void)reported;
        return {};
    }
}

inline std::optional<uint32_t> museum_exhibit_reference(std::string_view model, uint32_t bones, uint32_t shapes) {
    if (!stream_facilities()) return {};
    Asset request;
    request.kind = native_scene::asset_channel::Kind::museum_exhibit;
    request.bone_count = bones;
    request.item_id = shapes;
    const auto archive = native_scene::museum_exhibits::archive_for_model(model);
    if (!Asset::assign(request.archive, archive) || !Asset::assign(request.model, model) || !request.valid()) return {};
    std::lock_guard guard(lock);
    const auto opened_archive = opened.find(archive);
    if (opened_archive == opened.end() || !opened_archive->second.base) return {};
    return enroll(request);
}

inline std::optional<uint32_t> animated_texture_reference(std::string_view model, uint32_t bones, uint32_t original,
                                                          native_scene::AnimatedTextureBinding binding) {
    using native_scene::asset_channel::dynamic_bit;
    if (!enabled() || !(original & dynamic_bit) || !native_scene::valid_animated_texture_binding(model, binding)) return {};
    Asset request;
    request.kind = native_scene::asset_channel::Kind::animated_texture;
    request.bone_count = bones;
    request.item_id = binding.shape | (binding.sampler << 16);
    request.body_digest = binding.fingerprint;
    request.fabric_digest = uint64_t{original & ~dynamic_bit} + 1;
    if (!Asset::assign(request.archive, model) || !Asset::assign(request.model, model)) return {};
    std::lock_guard guard(lock);
    return enroll(request);
}

inline std::optional<uint32_t> model_reference(std::string_view model, uint32_t bones,
                                               std::array<uint64_t, 2> remakes, bool field = false,
                                               uint32_t shape_mask = 0, uint32_t television_frames = 0,
                                               uint64_t television_signature = 0) {
    if (!enabled() || !(field ? field_model(model) || facility_model(model) : model.starts_with("Ftr")) ||
        !native_scene::asset_channel::valid_name(model)) return {};
    std::lock_guard guard(lock);
    const auto museum = field ? native_scene::museum_rooms::archive(model) : std::string_view{};
    const auto* tree = field ? native_scene::interactive_tree(model) : nullptr;
    auto match = opened.find(tree ? tree->archive : museum.empty() ? model : museum);
    if (field && !tree && museum.empty() && (match == opened.end() || !match->second.base))
        for (size_t length = model.size(); length > 3; --length) {
            const auto parent = opened.find(model.substr(0, length));
            if (parent != opened.end() && parent->second.base) {
                match = parent;
                break;
            }
        }
    if (match == opened.end() || !match->second.base) return {};
    Asset request;
    Asset::assign(request.archive, match->first);
    Asset::assign(request.model, model);
    request.bone_count = bones;
    request.kind = field ? native_scene::asset_channel::Kind::field : native_scene::asset_channel::Kind::furniture;
    request.item_id = shape_mask;
    request.body_digest = remakes[0];
    request.fabric_digest = remakes[1];
    const auto select = [](auto& target, const auto& candidates, uint64_t digest) {
        if (digest || candidates.empty()) return true;
        return candidates.size() == 1 && Asset::assign(target, *candidates.begin());
    };
    if (!select(request.body, match->second.body, request.body_digest)) return {};
    if (television_frames) {
        if (field || !native_scene::television_program::model(model) || !television_signature) return {};
        request.kind = native_scene::asset_channel::Kind::television;
        request.item_id = television_frames;
        request.fabric_digest = television_signature;
    } else if (!select(request.fabric, match->second.fabric, request.fabric_digest)) return {};
    return enroll(request);
}

inline std::optional<uint32_t> countdown_reference(uint32_t shape) {
    Asset request;
    Asset::assign(request.archive, native_scene::countdown_board);
    Asset::assign(request.model, native_scene::countdown_board);
    request.kind = native_scene::asset_channel::Kind::countdown;
    request.bone_count = 1;
    request.item_id = shape;
    std::lock_guard guard(lock);
    const auto found = opened.find(native_scene::countdown_board);
    if (found != opened.end() && found->second.locales.size() == 1)
        Asset::assign(request.body, *found->second.locales.begin());
    return enroll(request);
}

inline std::optional<uint32_t> room_environment_reference(std::string_view model, uint32_t textures) {
    Asset request;
    if (!Asset::assign(request.archive, model) || !Asset::assign(request.model, model)) return {};
    request.kind = native_scene::asset_channel::Kind::room_environment;
    request.bone_count = 1;
    request.item_id = textures;
    std::lock_guard guard(lock);
    return enroll(request);
}

inline std::optional<uint32_t> room_surface_reference(std::string_view model, uint32_t bones,
                                                       uint16_t shape, std::string_view finish) {
    Asset request;
    if (!Asset::assign(request.archive, model) || !Asset::assign(request.model, model) ||
        (!finish.empty() && !Asset::assign(request.body, finish))) return {};
    request.kind = native_scene::asset_channel::Kind::room_surface;
    request.bone_count = bones;
    request.item_id = shape;
    std::lock_guard guard(lock);
    const auto found = opened.find(model);
    if (found == opened.end() || !found->second.base) return {};
    return enroll(request);
}

inline bool has_localized_sign(std::string_view model) {
    std::lock_guard guard(lock);
    const auto found = opened.find(model);
    return found != opened.end() && !found->second.locales.empty();
}

inline std::optional<uint32_t> localized_sign_reference(std::string_view model, uint32_t bones, uint16_t shape,
                                                       uint64_t fingerprint) {
    Asset request;
    if (!Asset::assign(request.archive, model) || !Asset::assign(request.model, model) || !fingerprint) return {};
    request.kind = native_scene::asset_channel::Kind::localized_sign;
    request.bone_count = bones;
    request.item_id = shape;
    request.body_digest = fingerprint;
    std::lock_guard guard(lock);
    const auto found = opened.find(model);
    if (found == opened.end() || found->second.locales.empty()) return {};
    if (found->second.locales.size() == 1) Asset::assign(request.body, *found->second.locales.begin());
    return enroll(request);
}

inline std::optional<uint32_t> clothing_display_reference(std::string_view model, uint32_t shapes,
                                                           const std::array<uint64_t, 2>& textures) {
    Asset request;
    if (!Asset::assign(request.archive, model) || !Asset::assign(request.model, model)) return {};
    request.kind = native_scene::asset_channel::Kind::clothing_display;
    request.bone_count = 1;
    request.item_id = shapes;
    request.body_digest = textures[0];
    request.fabric_digest = textures[1];
    std::lock_guard guard(lock);
    return enroll(request);
}

inline void encode_base_color(char* field, const std::array<float, 4>& color) {
    // Preserve the live linear RGB values in the registry without a text-to-float round trip.
    constexpr std::string_view hex{"0123456789abcdef"};
    for (size_t channel = 0; channel < 3; ++channel) {
        uint32_t bits;
        std::memcpy(&bits, &color[channel], sizeof(bits));
        for (unsigned digit = 0; digit != 8; ++digit)
            field[8 * channel + digit] = hex[(bits >> (28 - 4 * digit)) & 15];
    }
}

inline std::optional<uint32_t> equipped_reference(native_scene::asset_channel::Kind kind, std::string_view category,
                                                  std::string_view model, uint32_t item_id, uint32_t bones,
                                                  const std::optional<std::array<float, 4>>& color = {}) {
    if (!enabled()) return {};
    Asset request;
    if (!Asset::assign(request.archive, category) || !Asset::assign(request.model, model)) return {};
    request.kind = kind;
    request.item_id = item_id;
    request.bone_count = bones;
    if (color) encode_base_color(request.body.data(), *color);
    std::lock_guard guard(lock);
    return enroll(request);
}

inline std::optional<uint32_t> held_tool_reference(std::string_view model, uint32_t item, uint32_t bones,
                                                   uint16_t shapes, std::array<uint64_t, 2> remakes) {
    if (!enabled() || !shapes) return {};
    Asset request;
    Asset::assign(request.archive, "Tool");
    if (!Asset::assign(request.model, model)) return {};
    std::snprintf(request.body.data(), request.body.size(), "%04x", unsigned(shapes));
    request.kind = native_scene::asset_channel::Kind::held_tool;
    request.item_id = item;
    request.bone_count = bones;
    request.body_digest = remakes[0];
    request.fabric_digest = remakes[1];
    std::lock_guard guard(lock);
    return enroll(request);
}

inline std::optional<uint32_t> face_reference(std::string_view expression, uint32_t selectors,
                                              uint64_t albedo, uint64_t mix, uint64_t normal = 0) {
    if (!enabled()) return {};
    Asset request;
    Asset::assign(request.archive, "PlayerBody");
    if (!Asset::assign(request.model, expression)) return {};
    request.kind = native_scene::asset_channel::Kind::face;
    request.bone_count = 30;
    request.item_id = selectors;
    request.body_digest = albedo;
    request.fabric_digest = mix;
    native_scene::asset_channel::assign_face_normal(request, normal);
    std::lock_guard guard(lock);
    request.body = opened_face_textures[expression.starts_with("mEye_") ? 0 : 1];
    return enroll(request);
}

inline std::optional<uint32_t> hair_reference(std::string_view model, uint32_t bones, uint32_t coverage,
                                              const std::array<float, 4>& color,
                                              const std::optional<std::array<std::array<float, 4>, 2>>& scalp_colors) {
    if (!enabled()) return {};
    Asset request;
    if (!Asset::assign(request.archive, model) || !Asset::assign(request.model, model)) return {};
    encode_base_color(request.body.data(), color);
    if (scalp_colors) {
        encode_base_color(request.fabric.data(), (*scalp_colors)[0]);
        encode_base_color(request.fabric.data() + 24, (*scalp_colors)[1]);
    }
    request.kind = native_scene::asset_channel::Kind::hair;
    request.bone_count = bones;
    request.item_id = coverage;
    std::lock_guard guard(lock);
    return enroll(request);
}

inline std::optional<uint32_t> socks_reference(uint16_t item, uint8_t skin) {
    if (!enabled()) return {};
    Asset request;
    Asset::assign(request.archive, "PlayerBody");
    Asset::assign(request.model, "Body__mSocks");
    request.kind = native_scene::asset_channel::Kind::socks;
    request.bone_count = 30;
    request.item_id = uint32_t(item) | (uint32_t(skin) << 16);
    std::lock_guard guard(lock);
    return enroll(request);
}

inline std::optional<uint32_t> resident_skin_reference(uint8_t skin) {
    if (!enabled()) return {};
    Asset request;
    Asset::assign(request.archive, "PlayerBody");
    Asset::assign(request.model, "Body__mSkin");
    request.kind = native_scene::asset_channel::Kind::resident_skin;
    request.bone_count = 30;
    request.item_id = skin;
    std::lock_guard guard(lock);
    return enroll(request);
}

inline std::optional<uint32_t> resident_detail_reference(std::string_view shape,
        const std::array<float, 4>& base_color, const std::array<float, 4>* cheek_color = nullptr,
        uint32_t cheek_texture = 0) {
    if (!enabled()) return {};
    Asset request;
    Asset::assign(request.archive, "PlayerBody");
    if (!Asset::assign(request.model, shape)) return {};
    request.kind = native_scene::asset_channel::Kind::resident_detail;
    request.bone_count = cheek_color ? 30 : 1;
    request.item_id = cheek_texture;
    encode_base_color(request.body.data(), base_color);
    if (cheek_color) encode_base_color(request.fabric.data(), *cheek_color);
    std::lock_guard guard(lock);
    return enroll(request);
}

inline std::optional<uint32_t> enroll_villager_reference(Asset request, std::string_view name, uint16_t bones,
                                                        uint16_t shape, const VillagerMouthBindings* mouth) {
    if (!Asset::assign(request.archive, name) || !Asset::assign(request.model, name)) return {};
    request.kind = native_scene::asset_channel::Kind::villager;
    if (native_scene::asset_channel::npc_outfit_model(name))
        request.kind = native_scene::asset_channel::Kind::villager_outfit;
    else if (native_scene::asset_channel::npc_attachment_model(name))
        request.kind = native_scene::asset_channel::Kind::npc_attachment;
    request.bone_count = bones;
    request.item_id = shape;
    if (mouth && !request.assign_villager_mouth_bindings(*mouth)) return {};
    std::lock_guard guard(lock);
    const auto match = opened.find(name);
    if (match == opened.end() || !match->second.base) return {};
    return enroll(request);
}

inline std::optional<uint32_t> villager_reference(std::string_view name, uint16_t bones, uint16_t shape,
                                                  uint64_t color, uint64_t opacity = 0) {
    Asset request;
    request.body_digest = color;
    request.fabric_digest = opacity;
    return enroll_villager_reference(request, name, bones, shape, nullptr);
}

inline std::optional<uint32_t> villager_reference(std::string_view name, uint16_t bones, uint16_t shape,
                                                  const VillagerMouthBindings& mouth) {
    return enroll_villager_reference({}, name, bones, shape, &mouth);
}

inline bool stream_roads() {
    static const bool requested = [] {
        const auto* setting = std::getenv("NX_NATIVE_SCENE_STREAM_ROADS");
        return setting && std::string_view(setting) == "1" && enabled();
    }();
    return requested;
}

inline std::optional<uint32_t> road_reference(uint32_t key) {
    Asset request;
    Asset::assign(request.archive, "FldUnitRoad");
    Asset::assign(request.model, "Road");
    request.kind = native_scene::asset_channel::Kind::road;
    request.bone_count = 1;
    request.item_id = key;
    std::lock_guard guard(lock);
    return enroll(request);
}

inline std::optional<uint32_t> house_reference(std::string_view name, uint32_t attachment, uint32_t bones) {
    if (!enabled()) return {};
    Asset request;
    if (!Asset::assign(request.archive, name) || !Asset::assign(request.model, name)) return {};
    request.kind = native_scene::asset_channel::Kind::house;
    request.bone_count = bones;
    request.item_id = attachment;
    std::lock_guard guard(lock);
    return enroll(request);
}

}  // namespace native_furniture_source
