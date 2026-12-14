#pragma once

#include "render.h"

#include <algorithm>
#include <array>
#include <optional>
#include <utility>
#include <vector>

namespace native_scene {

enum class LiveTextureLane { objects, world, shoreline };

// One lane submits slices at a time. Completed textures stay private to the
// renderer and can wait for the matching asset while another lane uploads.
class LiveTextureStaging {
public:
    explicit LiveTextureStaging(OffscreenRenderer& renderer) : renderer_(renderer) {}

    bool owns(LiveTextureLane lane) const noexcept { return candidates_[index(lane)].has_value(); }
    bool available(LiveTextureLane lane) const noexcept { return !uploading_ || uploading_ == lane; }

    StreamedTextureStage advance(LiveTextureLane lane, std::span<const Texture> textures,
                                 std::span<const StreamedTextureDigest> digests, size_t budget) {
        if (!available(lane)) return {};
        auto& candidate = candidates_[index(lane)];
        if (!candidate) candidate.emplace(digests.begin(), digests.end());
        uploading_ = lane;
        const auto result = renderer_.stage_asset_textures(textures, digests, budget);
        if (result.ready) uploading_.reset();
        return result;
    }

    void release(LiveTextureLane lane) {
        if (!owns(lane)) return;
        auto& candidate = candidates_[index(lane)];
        auto retired = std::move(*candidate);
        candidate.reset();
        if (uploading_ == lane) uploading_.reset();
        std::erase_if(retired, [&](const auto& digest) {
            return std::ranges::any_of(candidates_, [&](const auto& other) {
                return other && std::ranges::find(*other, digest) != other->end();
            });
        });
        renderer_.discard_staged_asset_textures(retired);
    }

    void pause_background() {
        if (uploading_ && *uploading_ != LiveTextureLane::shoreline) release(*uploading_);
    }

private:
    static size_t index(LiveTextureLane lane) { return static_cast<size_t>(lane); }

    OffscreenRenderer& renderer_;
    std::optional<LiveTextureLane> uploading_;
    std::array<std::optional<std::vector<StreamedTextureDigest>>, 3> candidates_;
};

}  // namespace native_scene
