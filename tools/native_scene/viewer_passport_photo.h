#pragma once

#include "frame_stream.h"
#include "hud_capture/passport_photo_channel.h"
#include "render.h"

#include <cmath>
#include <iostream>
#include <optional>

namespace native_scene {

class LivePassportPhoto {
public:
    explicit LivePassportPhoto(std::wstring_view name) : name_(name) {}

    void resolve(TypedSceneFrame& frame, OffscreenRenderer& renderer) {
        for (auto sprite = frame.sprites.begin(); sprite != frame.sprites.end();) {
            if (!passport_photo::is_photo(sprite->texture)) {
                ++sprite;
                continue;
            }
            const auto revision = sprite->texture & passport_photo::revision_mask;
            if (revision != revision_) prepare(revision, renderer);
            if (!uploaded_ || revision != revision_) sprite = frame.sprites.erase(sprite);
            else {
                sprite->texture = *uploaded_;
                ++sprite;
            }
        }
    }

    size_t texture_limit() const { return uploaded_ ? size_t(*uploaded_) + 1 : 0; }

private:
    void prepare(uint32_t revision, OffscreenRenderer& renderer) {
        namespace photo = passport_photo;
        if (!channel_ || !*channel_) channel_.emplace(name_, false);
        std::vector<uint8_t> pixels;
        if (!channel_->read(revision, pixels)) return;
        if (pixels != last_rgba_) {
            Texture image;
            image.width = image.height = photo::extent;
            image.clamp = true;
            image.rgba = pixels;
            constexpr float corner = photo::extent * .19f;
            for (unsigned y = 0; y < photo::extent; ++y) {
                for (unsigned x = 0; x < photo::extent; ++x) {
                    const auto dx = std::max(0.f, corner - (std::min(x, photo::extent - 1 - x) + .5f));
                    const auto dy = std::max(0.f, corner - (std::min(y, photo::extent - 1 - y) + .5f));
                    const auto alpha = std::clamp(corner + .5f - std::sqrt(dx * dx + dy * dy), 0.f, 1.f);
                    auto* rgba = &image.rgba[(size_t(y) * photo::extent + x) * 4];
                    constexpr std::array<uint8_t, 3> tint{255, 250, 220};
                    for (size_t channel = 0; channel < tint.size(); ++channel)
                        rgba[channel] = uint8_t((4 * unsigned(rgba[channel]) + tint[channel]) / 5);
                    rgba[3] = uint8_t(255.f * alpha + .5f);
                }
            }
            uploaded_ = renderer.register_texture(image);
            last_rgba_ = std::move(pixels);
            std::cout << "live Passport photo registered revision=" << revision << " texture=" << *uploaded_ << std::endl;
        }
        revision_ = revision;
    }

    std::wstring name_;
    std::optional<passport_photo::Channel> channel_;
    std::optional<uint32_t> uploaded_;
    std::vector<uint8_t> last_rgba_;
    uint32_t revision_{};
};

} // namespace native_scene
