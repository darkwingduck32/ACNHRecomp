#pragma once

#include "hud_capture/clock_runtime_atlas.h"
#include "frame_stream.h"
#include "render.h"

#include <chrono>
#include <fstream>
#include <future>
#include <iostream>

namespace native_scene {

class LiveClockAtlas {
public:
    static std::optional<uint32_t> slot(const std::filesystem::path& catalog, std::span<const Texture> textures) {
        const auto manifest = catalog.parent_path() / "live-clock-atlas-slot.txt";
        if (!std::filesystem::exists(manifest)) return std::nullopt;
        std::ifstream input(manifest);
        uint32_t slot{};
        if (!(input >> slot) || slot >= textures.size() || (input >> std::ws).peek() != std::char_traits<char>::eof() ||
            textures[slot].width != 1 || textures[slot].height != 1 || textures[slot].bc5_signed)
            throw std::invalid_argument("runtime clock atlas slot differs from the asset catalog");
        return slot;
    }

    LiveClockAtlas(const std::filesystem::path& romfs, uint32_t slot)
        : slot_(slot), prepared_(std::async(std::launch::async, load_clock_atlas, romfs)) {}

    void poll(OffscreenRenderer& renderer) {
        if (prepared_.valid() && prepared_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            texture_ = renderer.register_texture(prepared_.get());
            std::cout << "live clock atlas registered slot=" << slot_ << " texture=" << *texture_ << std::endl;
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
    std::future<Texture> prepared_;
    std::optional<uint32_t> texture_;
};

}  // namespace native_scene
