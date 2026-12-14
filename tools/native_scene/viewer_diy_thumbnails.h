#pragma once

#include "frame_stream.h"
#include "game_asset.h"
#include "hud_capture/menu_icon_key.h"
#include "render.h"
#include "viewer_texture_digests.h"
#include "viewer_texture_staging.h"

#include <algorithm>
#include <chrono>
#include <future>
#include <iostream>
#include <unordered_map>

namespace native_scene {

class LiveDiyThumbnails {
public:
    explicit LiveDiyThumbnails(std::filesystem::path romfs)
        : romfs_(std::move(romfs)), archives_(std::async(std::launch::async, [romfs = romfs_] { return index(romfs); })) {}

    void resolve(TypedSceneFrame& frame) {
        std::vector<uint32_t> visible;
        for (auto& sprite : frame.sprites) {
            if (!menu_icon::is_icon(sprite.texture)) continue;
            if (const auto found = slots_.find(sprite.texture); found != slots_.end()) {
                if (found->second) sprite.texture = *found->second;
            } else if (std::ranges::find(visible, sprite.texture) == visible.end()) {
                visible.push_back(sprite.texture);
            }
        }
        // A changed category replaces unscheduled work from the prior view.
        requested_ = std::move(visible);
        std::erase_if(frame.sprites, [](const auto& sprite) { return menu_icon::is_icon(sprite.texture); });
        schedule();
    }

    bool poll(OffscreenRenderer& renderer, LiveTextureStaging& staging, size_t budget) {
        using namespace std::chrono_literals;
        if (!uploading_) {
            for (size_t index = 0; index < pending_.size(); ++index) {
                auto& active = pending_[index];
                if (!active || active->image.wait_for(0s) != std::future_status::ready) continue;
                active->decoded = active->image.get();
                if (active->decoded) {
                    uploading_ = index;
                    break;
                }
                finish(active, std::nullopt);
            }
        }
        if (!uploading_) return false;

        const auto& [texture, digest] = *pending_[*uploading_]->decoded;
        StreamedTextureStage slice;
        try {
            slice = staging.advance(lane_, std::span(&texture, 1), std::span(&digest, 1), budget);
        } catch (const std::length_error& error) {
            std::cerr << "live DIY thumbnail cache " << error.what() << '\n';
            finish_upload(staging, std::nullopt);
            return false;
        }
        return slice.submitted_bytes != 0 || (slice.ready && publish(renderer, staging));
    }

    bool publish(OffscreenRenderer& renderer, LiveTextureStaging& staging) {
        if (!uploading_) return false;
        const auto& [texture, digest] = *pending_[*uploading_]->decoded;
        std::optional<uint32_t> slot;
        try {
            slot = renderer.register_staged_texture(texture, digest);
        } catch (const std::length_error& error) {
            std::cerr << "live DIY thumbnail cache " << error.what() << '\n';
            finish_upload(staging, std::nullopt);
            return false;
        }
        if (!slot) return false;
        finish_upload(staging, slot);
        return true;
    }

    bool pending() const { return std::ranges::any_of(pending_, [](const auto& entry) { return entry.has_value(); }); }
    size_t texture_limit() const { return texture_limit_; }

private:
    static constexpr auto lane_ = LiveTextureLane::menu_icons;
    using Archives = std::unordered_map<uint32_t, std::string>;
    struct Prepared { Texture texture; StreamedTextureDigest digest; };
    struct Pending {
        uint32_t id;
        std::future<std::optional<Prepared>> image;
        std::optional<Prepared> decoded;
    };

    static Archives index(const std::filesystem::path& romfs) {
        constexpr std::string_view suffix = ".Nin_NX_NVN.zs";
        Archives result;
        for (const auto& file : std::filesystem::directory_iterator(romfs / "Model")) {
            auto archive = file.path().filename().string();
            if (!std::string_view(archive).ends_with(suffix)) continue;
            archive.resize(archive.size() - suffix.size());
            const auto id = menu_icon::archive_key(archive);
            if (!id) continue;
            const auto [prior, inserted] = result.try_emplace(id, archive);
            // An ambiguous selector must never resolve to another item's artwork.
            if (!inserted && prior->second != archive) prior->second.clear();
        }
        return result;
    }

    void schedule() {
        if (requested_.empty()) return;
        for (auto& active : pending_) {
            if (active) continue;
            const auto next = std::ranges::find_if(requested_, [&](uint32_t id) {
                return !slots_.contains(id) && std::ranges::none_of(pending_, [&](const auto& other) {
                    return other && other->id == id;
                });
            });
            if (next == requested_.end()) break;
            active = Pending{*next, std::async(std::launch::async, [id = *next, romfs = romfs_, archives = archives_] {
                try {
                    const auto& index = archives.get();
                    const auto found = index.find(id);
                    if (found != index.end() && !found->second.empty()) {
                        auto texture = read_diy_recipe_thumbnail(romfs, found->second);
                        const auto digest = digest_streamed_textures(std::span(&texture, 1)).front();
                        return std::optional{Prepared{std::move(texture), digest}};
                    }
                } catch (const std::exception& error) {
                    std::cerr << "live DIY thumbnail unavailable " << id << ' ' << error.what() << '\n';
                }
                return std::optional<Prepared>{};
            })};
        }
    }

    void finish(std::optional<Pending>& active, std::optional<uint32_t> slot) {
        const auto id = active->id;
        if (slot) {
            texture_limit_ = std::max(texture_limit_, size_t(*slot) + 1);
            std::cout << "live DIY thumbnail registered key=" << id << " slot=" << *slot << '\n';
        }
        slots_.emplace(id, slot);
        active.reset();
        schedule();
    }

    void finish_upload(LiveTextureStaging& staging, std::optional<uint32_t> slot) {
        staging.release(lane_);
        auto& active = pending_[*uploading_];
        uploading_.reset();
        finish(active, slot);
    }

    std::filesystem::path romfs_;
    std::unordered_map<uint32_t, std::optional<uint32_t>> slots_;
    std::shared_future<Archives> archives_;
    std::vector<uint32_t> requested_;
    std::array<std::optional<Pending>, 2> pending_;
    std::optional<size_t> uploading_;
    size_t texture_limit_{};
};
}
