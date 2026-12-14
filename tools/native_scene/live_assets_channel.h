#pragma once

#include "furnishing_flame.h"
#include "fire_smoke.h"
#include "fire_ignition.h"
#include "field_bursts.h"
#include "shovel_contact.h"
#include "shovel_opening.h"
#include "shore_contact_reference.h"
#include "watering_particles.h"
#include "rain_weather.h"
#include "fountain_effects.h"
#include "held_item_family.h"

#include "animated_texture_binding.h"

#include "windows_channel.h"
#include "field_model_names.h"
#include "hud_capture/menu_icon_key.h"
#include "museum_exhibits.h"
#include "furnishing_flow.h"
#include "reaction_particle_profiles.h"
#include "room_environment.h"
#include "rooted_crops.h"
#include "television_program.h"
#include "tree_leaf_particles.h"
#include "flower_contact.h"
#include "river_ripples.h"
#include "swimming_wake.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <optional>
#include <unordered_map>

namespace native_scene::asset_channel {

// High-bit references describe an object in the optional live registry. The
// low IDs and their catalog digest retain their existing wire format.
inline constexpr uint32_t dynamic_bit = 0x80000000u;
inline constexpr uint32_t page_capacity = 512;
inline constexpr std::string_view custom_shirt = "PlayerTopsTopYshirtsmydesignN";
inline constexpr std::string_view island_flag_shape = "FlagMain__mMyDesign";
inline constexpr std::string_view design_easel = "FtrMydesignEasel";
inline constexpr std::string_view ground_design_archive = "FldUnitRoadMyDesign";
inline constexpr std::string_view ground_design_model = "RoadMyDesign0A_0";
inline constexpr std::string_view face_paint_shape = "Paint__mPaint";
inline constexpr uint32_t house_curtain_attachment = UINT32_MAX;
inline constexpr uint32_t house_snow_attachment = UINT32_MAX - 1;
inline constexpr uint32_t max_house_curtain_bones = 10;
enum class Kind : uint32_t {
    furniture = 0, held_tool = 1, clothing = 2, face = 3, road = 4, house = 5,
    field = 6, socks = 7, hair = 8, resident_skin = 9, villager = 10,
    villager_outfit = 11, outfit_texture = 12, npc_attachment = 13, room_surface = 14, custom_shirt = 15,
    island_flag = 16, design_easel = 17, ground_design = 18, localized_sign = 19, clothing_display = 20,
    resident_detail = 21, face_paint = 22, reaction_particle = 23, countdown = 24, room_environment = 25,
    television = 26, fireplace = 27, fence_snow = 28, winter_plant = 29,
    museum_exhibit = 30, animated_texture = 31, room_archive = 32, rooted_crop = 33,
};

enum class RegistryUse { scene_assets, room_archives };

inline bool fence_snow_model(std::string_view archive, std::string_view model) {
    if (!archive.starts_with("Fence") || archive.size() < 6) return false;
    const auto base = archive == "FenceIkegakiSnow" ? std::string_view{"FenceIkegaki"} : archive;
    return model.size() == base.size() + 2 && model.starts_with(base) &&
           model[base.size()] == '_' && std::string_view{"ABCDGH"}.find(model.back()) != std::string_view::npos;
}

inline bool winter_plant_model(std::string_view archive, std::string_view model) {
    const auto family = winter_plant_family(model);
    return !family.empty() && archive.starts_with(family) && archive.substr(family.size()) == "Snow";
}

inline constexpr bool resident_nose(std::string_view model) {
    return model == "Nose00__mNose" || model == "Nose01__mNose" || model == "Nose02__mNose";
}

inline constexpr bool face_texture_archive(std::string_view name, bool eye) {
    const auto prefix = eye ? (name.starts_with("PlayerEyeBite") ? "PlayerEyeBite" : "PlayerEye") : "PlayerMouth";
    if (!name.starts_with(prefix)) return false;
    const auto ordinal = name.substr(std::string_view(prefix).size());
    return ordinal.size() == 2 && std::ranges::all_of(ordinal, [](char c) { return c >= '0' && c <= '9'; });
}

inline constexpr uint32_t island_flag_bones(std::string_view archive) {
    if (archive == "StrcOfficeA01") return 12;
    if (archive == "StrcAirPortA00Deck") return 11;
    return 0;
}

inline bool valid_name(std::string_view name) {
    return !name.empty() && name.size() < 64 && std::ranges::all_of(name, [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9') || c == '_';
    });
}

inline std::string_view localized_structure(std::string_view name) {
    if (!name.starts_with("Strc") || name.size() <= 9 || name[name.size() - 5] != '_') return {};
    const auto suffix = name.substr(name.size() - 4);
    if (suffix[0] < 'A' || suffix[0] > 'Z' || suffix[1] < 'A' || suffix[1] > 'Z' ||
        suffix[2] < 'a' || suffix[2] > 'z' || suffix[3] < 'a' || suffix[3] > 'z') return {};
    return name.substr(0, name.size() - 5);
}

inline std::string_view localized_sign_albedo(std::string_view material) {
    if (material == "mSignBoard") return "mSignBoard_Alb";
    if (material == "mWallSign") return "mWallSign_Alb";
    if (material == "mSign") return "mSign_Alb";
    if (material == "mBlackfridayDeco2") return "mBlackfridayDeco2_Alb";
    return {};
}

inline std::string_view facility_shell(std::string_view name) {
    if (const auto museum = museum_rooms::shell(name); !museum.empty()) return museum;
    constexpr std::array<std::string_view, 6> shells{
        "IdrAirPort00", "IdrMarket01", "IdrMarket02", "IdrOffice01", "IdrOfficeDemo01", "IdrTailor00"
    };
    const auto shell = std::ranges::find(shells, name);
    return shell == shells.end() ? std::string_view{} : *shell;
}

inline bool room_floor(std::string_view name) {
    constexpr std::string_view prefix = "RoomMdlFloor";
    if (!name.starts_with(prefix)) return false;
    const auto size = name.substr(prefix.size());
    const auto separator = size.find('x');
    const auto dimension = [](std::string_view value) {
        return value == "4" || value == "6" || value == "8" || value == "10";
    };
    return separator != size.npos && dimension(size.substr(0, separator)) && dimension(size.substr(separator + 1));
}

inline bool room_shell_model(std::string_view name) {
    return room_floor(name) || name == "RoomMdlWall" || name == "RoomMdlArch" ||
           (!name.ends_with("_pbc") && !name.ends_with("Cover") &&
            (name.starts_with("RoomMdlWindow") || name.starts_with("RoomMdlCurtain") ||
             name.starts_with("RoomMdlStairs") || name.starts_with("RoomMdlEntrance")));
}

inline bool room_archive_priority(std::string_view name) {
    return room_shell_model(name) || name == "RoomMdlEnv" || name.starts_with("RoomTex");
}

inline bool npc_species(std::string_view name) {
    return name.size() >= 3 && name[0] >= 'A' && name[0] <= 'Z' &&
           name[1] >= 'a' && name[1] <= 'z' && name[2] >= 'a' && name[2] <= 'z';
}

inline bool special_npc_model(std::string_view name) {
    return (name.size() == 8 || (name.size() == 9 && name[8] >= 'A' && name[8] <= 'Z')) &&
           name.starts_with("NpcSp") && npc_species(name.substr(5));
}

inline bool villager_model(std::string_view name) {
    return name.size() == 11 && name.starts_with("NpcNml") && npc_species(name.substr(6)) &&
           name[9] >= '0' && name[9] <= '9' && name[10] >= '0' && name[10] <= '9';
}

inline bool npc_body_model(std::string_view name) {
    return villager_model(name) || special_npc_model(name);
}

inline bool npc_face_mix_mask(std::string_view name, uint32_t shape) {
    return name == "NpcSpGstB" && (shape == 2 || shape == 3);
}

struct VillagerMouthBindings {
    static constexpr uint32_t offset_bits = 27;
    static constexpr uint32_t offset_limit = 1u << offset_bits;
    static constexpr std::string_view tag = "mMouth";

    uint32_t albedo{}, normal{}, mix{};

    bool valid() const {
        return albedo && normal && mix && albedo < offset_limit && normal < offset_limit && mix < offset_limit &&
               albedo != normal && albedo != mix && normal != mix;
    }

    bool operator==(const VillagerMouthBindings&) const = default;
};

inline bool villager_outfit_model(std::string_view name) {
    constexpr std::string_view prefix = "NpcNmlTops";
    if (name.size() <= prefix.size() + 3 || !name.starts_with(prefix)) return false;
    const auto species = name.substr(prefix.size(), 3);
    const auto style = name.substr(prefix.size() + 3);
    return npc_species(species) && (style.back() == 'H' || style.back() == 'L' || style.back() == 'N') &&
           (style.substr(0, style.size() - 1) == "Tshirts" || style.substr(0, style.size() - 1) == "Onepiece");
}

struct OutfitMaterial {
    std::string_view model_prefix, material, albedo, opacity;
};
inline constexpr std::array special_outfit_materials{
    OutfitMaterial{"NpcSpTops", "mTops", "mTops_Alb", "mTops_OP"},
    OutfitMaterial{"NpcSpBottoms", "mBottoms", "mBottoms_Alb", "mBottoms_OP"},
    OutfitMaterial{"NpcSpShoes", "mShoes", "mShoes_Alb", "mShoes_OP"},
};

inline const OutfitMaterial* special_outfit_model(std::string_view name) {
    for (const auto& garment : special_outfit_materials) {
        if (!name.starts_with(garment.model_prefix)) continue;
        const auto suffix = name.substr(garment.model_prefix.size());
        if (suffix.size() > 3 && npc_species(suffix) && suffix[3] >= 'A' && suffix[3] <= 'Z' &&
            suffix.find('_') == std::string_view::npos) return &garment;
    }
    return nullptr;
}

inline bool npc_outfit_model(std::string_view name) {
    return villager_outfit_model(name) || special_outfit_model(name);
}

inline bool outfit_texture_archive(std::string_view name) {
    return name.starts_with("TopsTex") || name.starts_with("BottomsTex") || name.starts_with("SocksTex");
}

enum class ArchiveLoadPriority { none, menu, furnishing, resident, room };

inline ArchiveLoadPriority loading_archive_priority(std::string_view name) {
    if (room_archive_priority(name)) return ArchiveLoadPriority::room;
    if (menu_icon::archive_key(name)) return ArchiveLoadPriority::menu;
    const bool tool_model = name.starts_with("Tool") && !name.starts_with("ToolAnimation");
    if (name == "PlayerBody" || outfit_texture_archive(name) || face_texture_archive(name, true) ||
        face_texture_archive(name, false) || name.starts_with("PlayerHair") || name.starts_with("PlayerTops") ||
        name.starts_with("PlayerBottoms") || name.starts_with("Cap") || name.starts_with("Shoes") ||
        name.starts_with("Bag") || name.starts_with("Accessory") || tool_model || authored_umbrella(name))
        return ArchiveLoadPriority::resident;
    if (name.starts_with("Ftr") && !name.ends_with("_pbc")) return ArchiveLoadPriority::furnishing;
    return ArchiveLoadPriority::none;
}

inline constexpr std::array display_materials{
    OutfitMaterial{"FurnitureTops", "mTops", "mTops_Alb", "mTops_OP"},
    OutfitMaterial{"FurnitureBottoms", "mBottoms", "mBottoms_Alb", "mBottoms_OP"},
    OutfitMaterial{"Cap", "mCap", "mCap_Alb", {}},
    OutfitMaterial{"FtrHangerSocks", "mSocks", "mSocks_Alb", {}},
    OutfitMaterial{"FtrTorsoSocks", "mSocks", "mSocks_Alb", {}},
    OutfitMaterial{"FtrTorsoSocksBandage", "mSocks", "mSocks_Alb", {}},
};

inline const OutfitMaterial* clothing_display_model(std::string_view name) {
    for (const auto& material : display_materials) {
        if (material.material == "mSocks" ? name == material.model_prefix : name.starts_with(material.model_prefix))
            return &material;
    }
    return nullptr;
}

inline bool npc_attachment_model(std::string_view name) {
    return (name.size() > 4 && (name.starts_with("Tool") || name.starts_with("Cap"))) ||
           (name.size() > 9 && name.starts_with("Accessory")) || authored_umbrella(name);
}

struct Asset;
inline uint64_t face_normal_digest(const Asset& asset);

struct Asset {
    std::array<char, 64> archive{}, model{}, body{}, fabric{};
    uint32_t bone_count{};
    Kind kind{};
    uint32_t item_id{};
    uint64_t body_digest{}, fabric_digest{};

    AnimatedTextureBinding animated_binding() const {
        return {item_id & 0xffffu, item_id >> 16, body_digest};
    }

    static std::string_view name(const std::array<char, 64>& field) {
        return {field.data(), static_cast<size_t>(std::ranges::find(field, '\0') - field.begin())};
    }

    static bool assign(std::array<char, 64>& field, std::string_view value) {
        if (!valid_name(value)) return false;
        field = {};
        std::memcpy(field.data(), value.data(), value.size());
        return true;
    }

    // Tagged ordinary mouth: item_id is the shape, body is "mMouth", fabric is empty.
    // BRTI offsets relative to the model record are Alb in body_digest and Nrm
    // (bits 0-26) plus Mix (bits 27-53) in fabric_digest. Bits 54-63 are zero.
    // Untagged villager records still carry an optional Alb and the Wisp Mix mask.
    std::optional<VillagerMouthBindings> villager_mouth_bindings() const {
        constexpr auto bits = VillagerMouthBindings::offset_bits;
        constexpr auto limit = VillagerMouthBindings::offset_limit;
        if (kind != Kind::villager || !villager_model(name(model)) || name(body) != VillagerMouthBindings::tag ||
            fabric.front() || body_digest >= limit || (fabric_digest >> (2 * bits))) return {};
        const VillagerMouthBindings bindings{static_cast<uint32_t>(body_digest),
            static_cast<uint32_t>(fabric_digest & (limit - 1)), static_cast<uint32_t>(fabric_digest >> bits)};
        return bindings.valid() ? std::optional{bindings} : std::nullopt;
    }

    bool assign_villager_mouth_bindings(const VillagerMouthBindings& bindings) {
        if (kind != Kind::villager || !villager_model(name(model)) || !bindings.valid()) return false;
        assign(body, VillagerMouthBindings::tag);
        fabric = {};
        body_digest = bindings.albedo;
        fabric_digest = bindings.normal | (uint64_t(bindings.mix) << VillagerMouthBindings::offset_bits);
        return true;
    }

    bool valid() const {
        if (kind == Kind::room_archive)
            return archive == model && valid_name(name(archive)) &&
                   loading_archive_priority(name(archive)) != ArchiveLoadPriority::none &&
                   item_id && !bone_count && !body.front() && !fabric.front() && !body_digest && !fabric_digest;
        const bool headwear_color = kind == Kind::clothing && name(archive) == "cap" && name(body).size() == 24;
        const auto* display = kind == Kind::clothing_display ? clothing_display_model(name(model)) : nullptr;
        const auto museum = kind == Kind::field ? museum_rooms::archive(name(model)) : std::string_view{};
        const bool supported_kind = (kind == Kind::furniture && !item_id) ||
                                    (kind == Kind::animated_texture && name(archive) == name(model) &&
                                     !body.front() && !fabric.front() && fabric_digest && fabric_digest <= dynamic_bit &&
                                     valid_animated_texture_binding(name(model), animated_binding())) ||
                                    (kind == Kind::television && name(archive) == name(model) &&
                                     television_program::model(name(model)) && bone_count && bone_count <= 256 &&
                                     item_id && item_id <= television_program::max_frames &&
                                     !fabric.front() && fabric_digest) ||
                                    (kind == Kind::field && (!item_id || field_section_mask_model(name(model))) &&
                                     (museum.empty() || name(archive) == museum)) ||
                                    (kind == Kind::room_environment && bone_count == 1 &&
                                     name(archive) == name(model) && room_environment::model(name(model)) &&
                                     !body.front() && !fabric.front() && !body_digest && !fabric_digest &&
                                     std::ranges::all_of(room_environment::textures(item_id), [](uint8_t index) {
                                         return index < room_environment::texture_count;
                                     })) ||
                                    (kind == Kind::countdown && name(archive) == countdown_board &&
                                     name(model) == countdown_board && bone_count == 1 && item_id < countdown_sections &&
                                     (!body.front() || countdown_locale(name(body))) &&
                                     !fabric.front() && !body_digest && !fabric_digest) ||
                                    (kind == Kind::held_tool && item_id && item_id <= 0xffffu && bone_count <= 46 &&
                                     name(archive) == "Tool" && (!body.front() || name(body).size() == 4) && !fabric.front()) ||
                                    (kind == Kind::clothing && item_id && item_id <= 0xffffu &&
                                     (!body.front() || headwear_color) && !fabric.front() && !body_digest && !fabric_digest) ||
                                    (kind == Kind::custom_shirt && item_id <= 0xffffu && bone_count == 18 &&
                                     name(archive) == "tops" && name(model) == custom_shirt && !body.front() &&
                                     !fabric.front() && body_digest && !fabric_digest) ||
                                    (kind == Kind::island_flag && !item_id && bone_count == island_flag_bones(name(archive)) &&
                                     name(model) == island_flag_shape &&
                                     !body.front() && !fabric.front() && body_digest && !fabric_digest) ||
                                    (kind == Kind::design_easel && (item_id == 2 || item_id == 3) && bone_count == 1 &&
                                     name(archive) == design_easel && name(model) == design_easel &&
                                     !body.front() && !fabric.front() && body_digest && !fabric_digest) ||
                                    (kind == Kind::ground_design && !item_id && bone_count == 1 &&
                                     name(archive) == ground_design_archive && name(model) == ground_design_model &&
                                     !body.front() && !fabric.front() && body_digest && !fabric_digest) ||
                                    (kind == Kind::face_paint && !item_id && bone_count == 1 &&
                                     name(archive) == "PlayerBody" && name(model) == face_paint_shape &&
                                     !body.front() && !fabric.front() && body_digest && !fabric_digest) ||
                                    (kind == Kind::reaction_particle && bone_count == 1 && name(archive) == "Park_Static" &&
                                     !body.front() && !fabric.front() && !fabric_digest &&
                                     ((!body_digest && (item_id < reaction_particles::materials(name(model)) ||
                                                       (!item_id && tree_leaf_particles::named(name(model))) ||
                                                       (!item_id && flower_contact::find(name(model))) ||
                                                       (!item_id && name(model) == fire_smoke::asset) ||
                                                       (!item_id && name(model) == fire_ignition::asset) ||
                                                       (!item_id && field_bursts::named(name(model))) ||
                                                       (!item_id && shovel_contact::find(name(model))) ||
                                                       shovel_opening::material(name(model), item_id) ||
                                                       (!item_id && name(model) == watering_particles::name) ||
                                                       (!item_id && name(model) == watering_particles::damp_name) ||
                                                       (item_id == 1 && (name(model) == watering_particles::damp_name ||
                                                                         name(model) == watering_particles::special_damp_name)) ||
                                                       (item_id <= 1 && name(model) == watering_particles::water_splash_name) ||
                                                       (!item_id && name(model) == rain_weather::name) ||
                                                       (!item_id && name(model) == "Env_RainSplash") ||
                                                       river_ripples::supports(name(model), item_id) ||
                                                       swimming_wake::supports(name(model), item_id) ||
                                                       furnishing_flow::supports(name(model), item_id) ||
                                                       fountain_effects::supports(name(model), item_id))) ||
                                      (name(model) == reaction_particles::sprite_model && reaction_particles::reaction_ordinal(item_id) &&
                                       body_digest && body_digest != reaction_particles::no_binding))) ||
                                    (kind == Kind::fireplace && !item_id && bone_count == 1 && name(archive) == "Park_Static" &&
                                     furnishing_flame::named(name(model)) && !body.front() && !fabric.front() &&
                                     !body_digest && !fabric_digest) ||
                                    (kind == Kind::fence_snow && !item_id && bone_count == 1 &&
                                     fence_snow_model(name(archive), name(model)) && !body.front() && !fabric.front() &&
                                     !body_digest && !fabric_digest) ||
                                    (kind == Kind::winter_plant && !item_id && bone_count == 1 &&
                                     winter_plant_model(name(archive), name(model)) && !body.front() && !fabric.front() &&
                                     !body_digest && !fabric_digest) ||
                                    (kind == Kind::rooted_crop && !item_id && bone_count == 1 &&
                                     rooted_crop_archive(name(model)) == name(archive) && !body.front() && !fabric.front() &&
                                     !body_digest && !fabric_digest) ||
                                    (kind == Kind::museum_exhibit && item_id && bone_count <= 256 &&
                                     name(archive) == museum_exhibits::archive_for_model(name(model)) &&
                                     name(model) == museum_exhibits::model_for_archive(name(archive)) &&
                                     museum_exhibits::wing(name(model)) != museum_exhibits::Wing::none &&
                                     !body.front() && !fabric.front() && !body_digest && !fabric_digest) ||
                                    (kind == Kind::localized_sign && item_id <= 0xffu && bone_count <= 256 &&
                                     name(archive) == name(model) && name(model).starts_with("Strc") &&
                                     (!body.front() || localized_structure(name(body)) == name(model)) &&
                                     !fabric.front() && body_digest && !fabric_digest) ||
                                    (display && item_id && bone_count == 1 && name(archive) == name(model) &&
                                     !body.front() && !fabric.front() && body_digest &&
                                     bool(fabric_digest) == !display->opacity.empty()) ||
                                    (kind == Kind::face && item_id <= 0xffffu && bone_count == 30 &&
                                     name(archive) == "PlayerBody" &&
                                     (name(model).starts_with("mEye_") || name(model).starts_with("mMouth_")) &&
                                     (!body.front() || face_texture_archive(name(body), name(model).starts_with("mEye_"))) &&
                                     (!fabric.front() || face_normal_digest(*this)) && body_digest && fabric_digest) ||
                                    (kind == Kind::socks && item_id <= 0xffffffu && bone_count == 30 &&
                                     name(archive) == "PlayerBody" && name(model) == "Body__mSocks" &&
                                     !body.front() && !fabric.front() && !body_digest && !fabric_digest) ||
                                    (kind == Kind::resident_skin && item_id <= 0xffu && bone_count == 30 &&
                                     name(archive) == "PlayerBody" && name(model) == "Body__mSkin" &&
                                     !body.front() && !fabric.front() && !body_digest && !fabric_digest) ||
                                    (kind == Kind::resident_detail && name(archive) == "PlayerBody" &&
                                     !body_digest && !fabric_digest &&
                                     ((name(model) == "Body__mCheek" && item_id <= 2 && bone_count == 30 &&
                                       name(body).size() == 24 && name(fabric).size() == 24) ||
                                      ((resident_nose(name(model)) || name(model) == "EarL__mSkin" ||
                                        name(model) == "EarR__mSkin") && !item_id && bone_count == 1 &&
                                       name(body).size() == 24 && !fabric.front()))) ||
                                    (kind == Kind::villager && item_id <= 0xffu && bone_count <= 256 &&
                                     name(archive) == name(model) && npc_body_model(name(model)) &&
                                     (villager_mouth_bindings() ||
                                      (!body.front() && !fabric.front() && body_digest < VillagerMouthBindings::offset_limit &&
                                       (!fabric_digest || (body_digest && fabric_digest < VillagerMouthBindings::offset_limit &&
                                                           npc_face_mix_mask(name(model), item_id)))))) ||
                                    (kind == Kind::villager_outfit && item_id <= 0xffu && bone_count <= 256 &&
                                     name(archive) == name(model) && !body.front() && !fabric.front() && body_digest &&
                                     ((villager_outfit_model(name(model)) && fabric_digest) || special_outfit_model(name(model)))) ||
                                    (kind == Kind::outfit_texture && !item_id && bone_count == 1 &&
                                     name(archive) == name(model) && outfit_texture_archive(name(model)) &&
                                     !body.front() && !fabric.front() && !body_digest && !fabric_digest) ||
                                    (kind == Kind::npc_attachment && item_id <= 0xffu && bone_count <= 256 &&
                                     name(archive) == name(model) && npc_attachment_model(name(model)) &&
                                     !body.front() && !fabric.front() && !fabric_digest) ||
                                    (kind == Kind::room_surface && item_id <= 0xffu && bone_count <= 256 &&
                                     name(archive) == name(model) && room_shell_model(name(model)) &&
                                     (!body.front() || name(body).starts_with("RoomTex")) &&
                                     !fabric.front() && !body_digest && !fabric_digest) ||
                                    (kind == Kind::hair && item_id && item_id <= 255 && bone_count <= 46 &&
                                     name(archive) == name(model) && name(model).starts_with("PlayerHair") &&
                                     name(body).size() == 24 && !body_digest && !fabric_digest &&
                                     (name(fabric).size() == 48 || (!fabric.front() && item_id <= 15))) ||
                                    (kind == Kind::road && item_id && bone_count == 1 &&
                                     !body.front() && !fabric.front() && !body_digest && !fabric_digest) ||
                                    (kind == Kind::house &&
                                     ((item_id < bone_count && bone_count <= 3) ||
                                      (item_id == house_snow_attachment && bone_count == 1 && name(model) == name(archive) &&
                                       (name(model).starts_with("HouseRoof") || name(model).starts_with("HouseWall"))) ||
                                      (item_id == house_curtain_attachment && bone_count >= 4 &&
                                       bone_count <= max_house_curtain_bones && name(model).starts_with("HouseWall") &&
                                       name(model) == name(archive))) &&
                                     !body.front() && !fabric.front() && !body_digest && !fabric_digest);
        return supported_kind && valid_name(name(archive)) && valid_name(name(model)) && bone_count &&
               (!body.front() || valid_name(name(body))) && (!fabric.front() || valid_name(name(fabric)));
    }
    bool operator==(const Asset&) const = default;

    bool same_registration(const Asset& other) const {
        // For a face, the archive hint only affects the decoder's search order.
        if (kind == Kind::face && other.kind == Kind::face)
            return model == other.model && item_id == other.item_id &&
                   body_digest == other.body_digest && fabric_digest == other.fabric_digest &&
                   face_normal_digest(*this) == face_normal_digest(other);
        return *this == other;
    }
};

// The face entry uses the optional fabric name for its third texture digest.
inline uint64_t face_normal_digest(const Asset& asset) {
    if (asset.kind != Kind::face) return 0;
    const auto label = Asset::name(asset.fabric);
    if (label.size() != 16) return 0;
    uint64_t digest = 0;
    for (const char digit : label) {
        digest <<= 4;
        if (digit >= '0' && digit <= '9') digest |= static_cast<uint64_t>(digit - '0');
        else if (digit >= 'a' && digit <= 'f') digest |= static_cast<uint64_t>(digit - 'a' + 10);
        else return 0;
    }
    return digest;
}

inline void assign_face_normal(Asset& asset, uint64_t digest) {
    asset.fabric = {};
    if (!digest) return;
    constexpr std::string_view digits = "0123456789abcdef";
    for (size_t i = 16; i != 0; --i) {
        asset.fabric[i - 1] = digits[digest & 0xf];
        digest >>= 4;
    }
}

using AssetPage = std::array<Asset, page_capacity>;

// The first mapping also carries the committed count. Its layout matches the
// old single-page transport so current viewers can still read v2 producers.
struct Shared {
    alignas(4) volatile LONG count;
    AssetPage assets;
};

class Registry {
public:
    Registry(std::wstring_view channel, bool publisher, RegistryUse use = RegistryUse::scene_assets)
        : prefix_(win32_channel::prefix(channel)), publisher_(publisher), use_(use) {
        if (publisher_) first_ = map<Shared>(key(), true);
    }
    Registry(const Registry&) = delete;
    Registry& operator=(const Registry&) = delete;

    // Single publisher, serialized by its scene source. Entries are immutable
    // once committed. Retaining them makes late viewer attachment safe.
    std::optional<uint32_t> enroll(const Asset& asset) {
        if (!publisher_ || !valid_entry(asset)) return {};
        const auto hash = registration_hash(asset);
        const auto [first, last] = registrations_.equal_range(hash);
        for (auto it = first; it != last; ++it)
            if (entry(it->second).same_registration(asset)) return dynamic_bit | it->second;
        const auto count = size();
        if (count >= shore_contact::asset_id_limit) return {};
        auto& slot = entry(count);
        registrations_.emplace(hash, count);
        slot = asset;
        InterlockedExchange(&first_->view->count, static_cast<LONG>(count + 1));
        return dynamic_bit | count;
    }

    uint32_t size() {
        if (!first_) {
            first_ = map<Shared>(key(), false);
            if (!first_ && use_ == RegistryUse::scene_assets) {
                first_ = map<Shared>(prefix_ + L".assets-v2", false);
                legacy_ = bool(first_);
            }
            if (!first_) return 0;
        }
        const auto count = InterlockedCompareExchange(&first_->view->count, 0, 0);
        if (count < 0 || (legacy_ && static_cast<uint32_t>(count) > page_capacity))
            throw std::invalid_argument("invalid live asset registry length");
        return static_cast<uint32_t>(count);
    }

    Asset at(uint32_t index) {
        if (index >= size()) throw std::out_of_range("missing live asset registration");
        const auto asset = entry(index);
        if (!valid_entry(asset)) throw std::invalid_argument("invalid live asset registration");
        return asset;
    }

private:
    template<class Data>
    struct Mapping {
        win32_channel::Handle handle;
        Data* view{};
        ~Mapping() { if (view) UnmapViewOfFile(view); }
    };

    template<class Data>
    static std::unique_ptr<Mapping<Data>> map(const std::wstring& name, bool create) {
        win32_channel::Handle handle(create
            ? CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Data), name.c_str())
            : OpenFileMappingW(FILE_MAP_WRITE, FALSE, name.c_str()));
        const auto error = GetLastError();
        if (!create && !handle.get() && error == ERROR_FILE_NOT_FOUND) return {};
        if (!handle.get() || (create && error == ERROR_ALREADY_EXISTS))
            throw std::runtime_error(create ? "could not reserve live asset registry page" : "could not open live asset registry page");
        auto mapping = std::make_unique<Mapping<Data>>();
        mapping->view = static_cast<Data*>(MapViewOfFile(handle.get(), FILE_MAP_WRITE, 0, 0, sizeof(Data)));
        if (!mapping->view) throw std::runtime_error("could not map live asset registry page");
        mapping->handle.swap(handle);
        return mapping;
    }

    bool valid_entry(const Asset& asset) const {
        return (use_ == RegistryUse::room_archives) == (asset.kind == Kind::room_archive) && asset.valid();
    }

    std::wstring key() const {
        return prefix_ + (use_ == RegistryUse::room_archives ? L".room-archives-v1" : L".assets-v3");
    }

    Asset& entry(uint32_t index) {
        if (index < page_capacity) return first_->view->assets[index];
        const auto number = index / page_capacity;
        const auto found = pages_.find(number);
        if (found != pages_.end()) return (*found->second->view)[index % page_capacity];
        auto next = map<AssetPage>(key() + L"." + std::to_wstring(number), publisher_);
        if (!next) throw std::invalid_argument("missing published live asset page");
        const auto page = pages_.emplace(number, std::move(next)).first;
        return (*page->second->view)[index % page_capacity];
    }

    static uint64_t registration_hash(const Asset& asset) {
        uint64_t hash = static_cast<uint32_t>(asset.kind);
        const auto combine = [&](uint64_t value) {
            hash ^= value + 0x9e3779b97f4a7c15ull + (hash << 6) + (hash >> 2);
        };
        const auto name = [&](const auto& field) {
            combine(std::hash<std::string_view>{}(Asset::name(field)));
        };
        name(asset.model);
        combine(asset.item_id);
        combine(asset.body_digest);
        combine(asset.fabric_digest);
        if (asset.kind == Kind::face) {
            combine(face_normal_digest(asset));
        } else {
            name(asset.archive);
            name(asset.body);
            name(asset.fabric);
            combine(asset.bone_count);
        }
        return hash;
    }

    std::wstring prefix_;
    bool publisher_;
    RegistryUse use_;
    bool legacy_{};
    std::unique_ptr<Mapping<Shared>> first_;
    std::unordered_map<uint32_t, std::unique_ptr<Mapping<AssetPage>>> pages_;
    std::unordered_multimap<uint64_t, uint32_t> registrations_;
};

}  // namespace native_scene::asset_channel
