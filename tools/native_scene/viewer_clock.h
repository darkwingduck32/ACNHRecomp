#pragma once

#include "hud_capture/clock_runtime_atlas.h"
#include "hud_capture/camera_guide_runtime_atlas.h"
#include "hud_capture/camera_filter_atlas.h"
#include "hud_capture/tool_ring_atlas.h"
#include "hud_capture/home_storage_atlas.h"
#include "hud_capture/wardrobe_atlas.h"
#include "hud_capture/critterpedia_atlas.h"
#include "hud_capture/dialogue_runtime_atlas.h"
#include "hud_capture/diy_recipe_atlas.h"
#include "hud_capture/nook_miles_atlas.h"
#include "hud_capture/passport_atlas.h"
#include "hud_capture/software_keyboard_atlas.h"
#include "hud_capture/phone_runtime_atlas.h"
#include "hud_capture/road_picker_runtime_atlas.h"
#include "frame_stream.h"
#include "render.h"
#include "viewer_texture_digests.h"
#include "viewer_texture_staging.h"
#include "windows_catalog.h"

#include <chrono>
#include <fstream>
#include <future>
#include <iostream>

namespace native_scene {

class LiveHudAtlas {
public:
    enum class Kind { clock, dialogue, road_picker, nook_phone, reaction_wheel, reaction_list, diy_recipes,
                      critterpedia, nook_miles, passport, software_keyboard, map_facilities, camera_guide, camera_filter, tool_ring,
                      home_storage, wardrobe };

    static std::optional<uint32_t> slot(const std::filesystem::path& manifest,
                                        std::span<const Texture> textures, Kind kind) {
        if (!std::filesystem::exists(manifest)) return std::nullopt;
        std::ifstream input(manifest);
        uint32_t slot{};
        if (!(input >> slot) || slot >= textures.size() ||
            (kind != Kind::dialogue && (input >> std::ws).peek() != std::char_traits<char>::eof()) ||
            textures[slot].width != 1 || textures[slot].height != 1 || textures[slot].bc5_signed)
            throw std::invalid_argument("runtime HUD atlas slot differs from the asset catalog");
        if (kind == Kind::dialogue) {
            const auto digest = catalog_digest::LockedFile(manifest).sha256();
            if (!std::ranges::equal(textures[slot].rgba, std::span(digest).first(4)))
                throw std::invalid_argument("runtime dialogue glyph table differs from the asset catalog");
        }
        if (kind == Kind::road_picker && !std::ranges::equal(textures[slot].rgba, std::string_view("RPK1")) &&
            !std::ranges::equal(textures[slot].rgba, std::string_view("RPK2")))
            throw std::invalid_argument("runtime road picker atlas differs from the asset catalog");
        if (kind == Kind::nook_phone && !std::ranges::equal(textures[slot].rgba, std::string_view("NPH1")))
            throw std::invalid_argument("runtime phone atlas differs from the asset catalog");
        if (kind == Kind::reaction_wheel && !std::ranges::equal(textures[slot].rgba, std::string_view("RCW1")))
            throw std::invalid_argument("runtime reaction wheel atlas differs from the asset catalog");
        if (kind == Kind::reaction_list && !std::ranges::equal(textures[slot].rgba, std::string_view("RCL1")))
            throw std::invalid_argument("runtime reaction list atlas differs from the asset catalog");
        return slot;
    }

    LiveHudAtlas(const std::filesystem::path& romfs, const std::filesystem::path& manifest, uint32_t slot, Kind kind)
        : slot_(slot), kind_(kind), prepared_(std::async(std::launch::async, [=] {
            auto asset = decode(romfs, manifest, slot, kind);
            auto digests = digest_streamed_textures(std::span(&asset, 1));
            return Prepared{std::move(asset), digests.front()};
        })) {}

    bool ready_to_upload() const {
        return decoded_ || (prepared_.valid() && prepared_.wait_for(std::chrono::seconds(0)) == std::future_status::ready);
    }

    bool upload(OffscreenRenderer& renderer, LiveTextureStaging& staging, size_t bytes) {
        if (!decoded_) decoded_ = prepared_.get();
        const auto& [asset, digest] = *decoded_;
        constexpr auto lane = LiveTextureLane::hud;
        const auto slice = staging.advance(lane, std::span(&asset, 1), std::span(&digest, 1), bytes);
        return slice.submitted_bytes != 0 || (slice.ready && publish(renderer, staging));
    }

    bool publish(OffscreenRenderer& renderer, LiveTextureStaging& staging) {
        texture_ = renderer.register_staged_texture(decoded_->texture, decoded_->digest);
        if (!texture_) return false;
        staging.release(LiveTextureLane::hud);
        decoded_.reset();
        constexpr std::array names{"clock", "dialogue", "road picker", "NookPhone", "reaction wheel", "reaction list",
                                   "DIY Recipes", "Critterpedia", "Nook Miles", "Passport", "software keyboard",
                                   "Map facilities", "Camera guide", "Camera filter", "Tool Ring", "Home storage", "Wardrobe"};
        std::cout << "live " << names[static_cast<size_t>(kind_)] << " atlas registered slot="
                  << slot_ << " texture=" << *texture_ << std::endl;
        return true;
    }

    void resolve(TypedSceneFrame& frame) {
        if (!texture_) {
            visible_ = std::erase_if(frame.sprites, [&](const auto& sprite) { return sprite.texture == slot_; }) != 0;
            return;
        }
        for (auto& sprite : frame.sprites)
            if (sprite.texture == slot_) sprite.texture = *texture_;
    }

    bool visible() const noexcept { return visible_; }
    std::optional<uint32_t> texture() const noexcept { return texture_; }
    size_t texture_limit() const noexcept {
        return texture_ ? size_t(*texture_) + 1 : 0;
    }

private:
    static Texture decode(const std::filesystem::path& romfs, const std::filesystem::path& manifest,
                          uint32_t slot, Kind kind) {
        switch (kind) {
        case Kind::clock: return load_clock_atlas(romfs);
        case Kind::dialogue: return load_dialogue_atlas(romfs, manifest, slot);
        case Kind::road_picker: return load_road_picker_atlas(romfs);
        case Kind::nook_phone: return load_nook_phone_atlas(romfs);
        case Kind::reaction_wheel: return read_reaction_wheel_atlas(romfs);
        case Kind::reaction_list: return read_reaction_list_atlas(romfs);
        case Kind::diy_recipes: return read_diy_recipe_atlas(romfs);
        case Kind::critterpedia: return read_critterpedia_atlas(romfs);
        case Kind::nook_miles: return read_nook_miles_atlas(romfs);
        case Kind::passport: return read_passport_atlas(romfs);
        case Kind::software_keyboard: return read_software_keyboard_atlas(romfs);
        case Kind::map_facilities: return read_map_facility_atlas(romfs);
        case Kind::camera_guide: return load_camera_guide_atlas(romfs);
        case Kind::camera_filter: return read_camera_filter_atlas(romfs);
        case Kind::tool_ring: return read_tool_ring_atlas(romfs);
        case Kind::home_storage: return read_home_storage_atlas(romfs);
        case Kind::wardrobe: return read_wardrobe_atlas(romfs);
        }
        throw std::invalid_argument("unknown runtime HUD atlas");
    }

    struct Prepared {
        Texture texture;
        StreamedTextureDigest digest;
    };

    uint32_t slot_;
    Kind kind_;
    std::future<Prepared> prepared_;
    std::optional<Prepared> decoded_;
    std::optional<uint32_t> texture_;
    bool visible_{};
};

}  // namespace native_scene
