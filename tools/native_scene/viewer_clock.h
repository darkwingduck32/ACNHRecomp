#pragma once

#include "hud_capture/clock_runtime_atlas.h"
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
#include "windows_catalog.h"

#include <chrono>
#include <fstream>
#include <future>
#include <iostream>

namespace native_scene {

class LiveHudAtlas {
public:
    enum class Kind { clock, dialogue, road_picker, nook_phone, reaction_wheel, reaction_list, diy_recipes,
                      critterpedia, nook_miles, passport, software_keyboard };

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
            if (kind == Kind::road_picker) return load_road_picker_atlas(romfs);
            if (kind == Kind::nook_phone) return load_nook_phone_atlas(romfs);
            if (kind == Kind::reaction_wheel) return read_reaction_wheel_atlas(romfs);
            if (kind == Kind::reaction_list) return read_reaction_list_atlas(romfs);
            if (kind == Kind::diy_recipes) return read_diy_recipe_atlas(romfs);
            if (kind == Kind::critterpedia) return read_critterpedia_atlas(romfs);
            if (kind == Kind::nook_miles) return read_nook_miles_atlas(romfs);
            if (kind == Kind::passport) return read_passport_atlas(romfs);
            if (kind == Kind::software_keyboard) return read_software_keyboard_atlas(romfs);
            return kind == Kind::clock ? load_clock_atlas(romfs) : load_dialogue_atlas(romfs, manifest, slot);
        })) {}

    void poll(OffscreenRenderer& renderer) {
        if (prepared_.valid() && prepared_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            texture_ = renderer.register_texture(prepared_.get());
            constexpr std::array names{"clock", "dialogue", "road picker", "NookPhone", "reaction wheel", "reaction list",
                                       "DIY Recipes", "Critterpedia", "Nook Miles", "Passport", "software keyboard"};
            const auto name = names[static_cast<size_t>(kind_)];
            std::cout << "live " << name << " atlas registered slot="
                      << slot_ << " texture=" << *texture_ << std::endl;
        }
    }

    void resolve(TypedSceneFrame& frame) const {
        if (!texture_) {
            std::erase_if(frame.sprites, [&](const auto& sprite) { return sprite.texture == slot_; });
            return;
        }
        for (auto& sprite : frame.sprites)
            if (sprite.texture == slot_) sprite.texture = *texture_;
    }

    size_t texture_limit() const noexcept {
        return texture_ ? size_t(*texture_) + 1 : 0;
    }

private:
    uint32_t slot_;
    Kind kind_;
    std::future<Texture> prepared_;
    std::optional<uint32_t> texture_;
};

}  // namespace native_scene
