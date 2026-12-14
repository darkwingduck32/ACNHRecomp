#pragma once

#include "render.h"

#include <algorithm>
#include <array>
#include <optional>
#include <utility>
#include <vector>

namespace native_scene {

enum class LiveTextureLane { objects, speculative_objects, world, speculative_world, shoreline, hud, menu_icons,
                             menu_icon_prefetch, count };

// Lanes retain their private images across frames. Only the submitting slice
// uses the renderer's shared transfer buffer and fence.
class LiveTextureStaging {
public:
    explicit LiveTextureStaging(OffscreenRenderer& renderer) : renderer_(renderer) {}

    bool owns(LiveTextureLane lane) const noexcept { return candidates_[index(lane)].has_value(); }
    StreamedTextureStage advance(LiveTextureLane lane, std::span<const Texture> textures,
                                 std::span<const StreamedTextureDigest> digests, size_t budget) {
        auto& candidate = candidates_[index(lane)];
        if (!candidate) candidate.emplace(Candidate{std::vector(digests.begin(), digests.end())});
        const auto result = renderer_.stage_asset_textures(textures, digests, budget);
        candidate->ready = result.ready;
        return result;
    }

    void release(LiveTextureLane lane) {
        if (!owns(lane)) return;
        auto& candidate = candidates_[index(lane)];
        auto retired = std::move(candidate->digests);
        candidate.reset();
        std::erase_if(retired, [&](const auto& digest) {
            return std::ranges::any_of(candidates_, [&](const auto& other) {
                return other && std::ranges::find(other->digests, digest) != other->digests.end();
            });
        });
        renderer_.discard_staged_asset_textures(retired);
    }

    void pause_background() {
        for (const auto lane : {LiveTextureLane::objects, LiveTextureLane::speculative_objects,
                               LiveTextureLane::world, LiveTextureLane::speculative_world}) {
            const auto& candidate = candidates_[index(lane)];
            if (candidate && !candidate->ready) release(lane);
        }
    }

private:
    static size_t index(LiveTextureLane lane) { return static_cast<size_t>(lane); }
    struct Candidate {
        std::vector<StreamedTextureDigest> digests;
        bool ready{};
    };

    OffscreenRenderer& renderer_;
    std::array<std::optional<Candidate>, static_cast<size_t>(LiveTextureLane::count)> candidates_;
};

}  // namespace native_scene
