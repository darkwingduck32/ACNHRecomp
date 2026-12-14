#pragma once

#include "frame_stream.h"
#include "game_asset.h"
#include "hud_capture/menu_icon_key.h"
#include "live_assets_channel.h"
#include "render.h"
#include "viewer_texture_digests.h"
#include "viewer_texture_staging.h"

#include <algorithm>
#include <chrono>
#include <deque>
#include <future>
#include <iostream>
#include <unordered_map>

namespace native_scene {

class LiveDiyThumbnails {
public:
    LiveDiyThumbnails(std::wstring_view channel, std::filesystem::path romfs)
        : archive_cues_(channel, false, asset_channel::RegistryUse::room_archives), romfs_(std::move(romfs)),
          archives_(std::async(std::launch::async, [romfs = romfs_] { return index(romfs); })) {}

    void collect_cues(uint64_t source) {
        latest_source_ = std::max(latest_source_, source);
        const auto count = archive_cues_.size();
        constexpr uint32_t max_recent = 128;
        constexpr size_t max_queued = 48;
        const auto start = std::max(next_cue_, count - std::min(count, max_recent));
        std::erase_if(cues_, [&](const auto& cue) { return expired(cue.source); });
        for (auto index = start; index < count && cues_.size() < max_queued; ++index) {
            const auto cue = archive_cues_.at(index);
            if (expired(cue.item_id)) continue;
            const auto key = menu_icon::archive_key(asset_channel::Asset::name(cue.archive));
            if (key && needs_decode(key) && std::ranges::find(cues_, key, &ArchiveCue::id) == cues_.end())
                cues_.push_back({key, cue.item_id});
        }
        next_cue_ = count;
        schedule();
    }

    void resolve(TypedSceneFrame& frame) {
        std::vector<uint32_t> visible;
        for (auto& sprite : frame.sprites) {
            if (!menu_icon::is_icon(sprite.texture)) continue;
            if (const auto found = slots_.find(sprite.texture); found != slots_.end()) {
                if (found->second) {
                    if (const auto warm = prefetched_.find(sprite.texture); warm != prefetched_.end()) {
                        std::cout << "live menu icon prefetch used key=" << sprite.texture << " cue=" << warm->second
                                  << " source=" << frame.id << '\n';
                        prefetched_.erase(warm);
                    }
                    sprite.texture = *found->second;
                }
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
        if (prefetching_ && is_visible(prefetching_->id) &&
            upload(prefetching_, prefetch_lane_, renderer, staging, budget)) return true;
        if (!uploading_) {
            for (size_t index = 0; index < pending_.size(); ++index) {
                if (prepare(pending_[index])) {
                    uploading_ = index;
                    break;
                }
            }
        }
        bool advanced = false;
        if (uploading_) {
            auto& entry = pending_[*uploading_];
            advanced = upload(entry, lane_, renderer, staging, budget);
            if (!entry) uploading_.reset();
        }
        schedule();
        return advanced;
    }

    bool poll_prefetch(OffscreenRenderer& renderer, LiveTextureStaging& staging, size_t budget) {
        if (!prefetching_ || is_visible(prefetching_->id)) return false;
        const bool advanced = upload(prefetching_, prefetch_lane_, renderer, staging, budget);
        schedule();
        return advanced;
    }

    bool publish(OffscreenRenderer& renderer, LiveTextureStaging& staging) {
        bool published = publish_entry(prefetching_, prefetch_lane_, renderer, staging);
        if (uploading_) {
            auto& entry = pending_[*uploading_];
            published |= publish_entry(entry, lane_, renderer, staging);
            if (!entry) uploading_.reset();
        }
        schedule();
        return published;
    }

    bool pending() const {
        return prefetching_ || std::ranges::any_of(pending_, [](const auto& entry) { return entry.has_value(); });
    }
    size_t texture_limit() const { return texture_limit_; }

private:
    static constexpr auto lane_ = LiveTextureLane::menu_icons;
    static constexpr auto prefetch_lane_ = LiveTextureLane::menu_icon_prefetch;
    static constexpr size_t max_prefetched_ = 12;
    using Archives = std::unordered_map<uint32_t, std::string>;
    struct ArchiveCue { uint32_t id, source; };
    struct Prepared { Texture texture; StreamedTextureDigest digest; };
    struct Pending {
        uint32_t id, cue_source;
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

    bool expired(uint32_t source) const { return latest_source_ > source && latest_source_ - source > 90; }

    bool is_visible(uint32_t id) const { return std::ranges::find(requested_, id) != requested_.end(); }

    bool needs_decode(uint32_t id) const {
        return !slots_.contains(id) && !(prefetching_ && prefetching_->id == id) &&
               std::ranges::none_of(pending_, [id](const auto& other) { return other && other->id == id; });
    }

    Pending decode(uint32_t id, uint32_t cue_source = 0) const {
        return Pending{id, cue_source, std::async(std::launch::async, [id, romfs = romfs_, archives = archives_] {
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

    void schedule() {
        for (auto& active : pending_) {
            if (active) continue;
            const auto next = std::ranges::find_if(requested_, [&](auto id) { return needs_decode(id); });
            if (next == requested_.end()) break;
            active = decode(*next);
        }
        if (prefetching_ || prefetched_.size() >= max_prefetched_ ||
            std::ranges::any_of(requested_, [&](auto id) { return !slots_.contains(id); })) return;
        while (!cues_.empty()) {
            const auto cue = cues_.front();
            cues_.pop_front();
            if (expired(cue.source) || !needs_decode(cue.id)) continue;
            prefetching_ = decode(cue.id, cue.source);
            std::cout << "live menu icon prefetch requested key=" << cue.id << " cue=" << cue.source << '\n';
            break;
        }
    }

    bool prepare(std::optional<Pending>& active) {
        if (!active) return false;
        if (active->decoded) return true;
        if (active->image.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
        active->decoded = active->image.get();
        if (active->decoded) return true;
        finish(active, std::nullopt);
        return false;
    }

    bool upload(std::optional<Pending>& entry, LiveTextureLane lane, OffscreenRenderer& renderer,
                LiveTextureStaging& staging, size_t budget) {
        if (!prepare(entry)) return false;
        const auto& [texture, digest] = *entry->decoded;
        StreamedTextureStage slice;
        try {
            slice = staging.advance(lane, std::span(&texture, 1), std::span(&digest, 1), budget);
        } catch (const std::length_error& error) {
            std::cerr << "live DIY thumbnail cache " << error.what() << '\n';
            staging.release(lane);
            finish(entry, std::nullopt);
            return false;
        }
        return slice.submitted_bytes != 0 || (slice.ready && publish_entry(entry, lane, renderer, staging));
    }

    bool publish_entry(std::optional<Pending>& entry, LiveTextureLane lane, OffscreenRenderer& renderer,
                       LiveTextureStaging& staging) {
        if (!entry || !entry->decoded || !staging.owns(lane)) return false;
        const auto& [texture, digest] = *entry->decoded;
        std::optional<uint32_t> slot;
        try {
            slot = renderer.register_staged_texture(texture, digest);
            if (!slot) return false;
        } catch (const std::length_error& error) {
            std::cerr << "live DIY thumbnail cache " << error.what() << '\n';
        }
        staging.release(lane);
        finish(entry, slot);
        return slot.has_value();
    }

    void finish(std::optional<Pending>& active, std::optional<uint32_t> slot) {
        const auto id = active->id;
        if (slot) {
            texture_limit_ = std::max(texture_limit_, size_t(*slot) + 1);
            std::cout << "live DIY thumbnail registered key=" << id << " slot=" << *slot << '\n';
            if (active->cue_source && !is_visible(id)) prefetched_.emplace(id, active->cue_source);
        }
        slots_.emplace(id, slot);
        active.reset();
    }

    asset_channel::Registry archive_cues_;
    uint32_t next_cue_{};
    uint64_t latest_source_{};
    std::filesystem::path romfs_;
    std::unordered_map<uint32_t, std::optional<uint32_t>> slots_;
    std::unordered_map<uint32_t, uint32_t> prefetched_;
    std::shared_future<Archives> archives_;
    std::vector<uint32_t> requested_;
    std::deque<ArchiveCue> cues_;
    std::array<std::optional<Pending>, 2> pending_;
    std::optional<Pending> prefetching_;
    std::optional<size_t> uploading_;
    size_t texture_limit_{};
};
}
