#pragma once

#include "asset_decoder_process.h"
#include "game_asset.h"
#include "island_layout_channel.h"
#include "render.h"
#include "viewer_playback.h"

#include <condition_variable>
#include <fstream>
#include <iostream>
#include <map>
#include <mutex>
#include <sstream>
#include <thread>
#include <utility>

namespace native_scene {

class LiveIslandLayout {
public:
    LiveIslandLayout(std::wstring_view channel, const std::array<std::filesystem::path, 4>& paths,
                     bool minimap, bool shoreline)
        : mailbox_(channel, false), romfs_(paths[0]), cache_(paths[1]), python_(paths[2]), untiler_(paths[3]),
          minimap_(minimap), shoreline_(shoreline),
          map_worker_(minimap ? std::jthread([this](std::stop_token stop) { decode_maps(stop); }) : std::jthread{}),
          shore_worker_(shoreline ? std::jthread([this](std::stop_token stop) { decode_shores(stop); }) : std::jthread{}) {}

    void poll(OffscreenRenderer& renderer, std::vector<MeshUse>& meshes) {
        if (auto update = mailbox_.updated(requested_)) {
            requested_ = update->revision;
            std::lock_guard lock(mutex_);
            if (shoreline_) {
                requested_acres_ = update->layout.acres;
                if (shore_acres_ == requested_acres_) {
                    shore_revision_ = requested_;
                } else if (const auto found = uploaded_shores_.find(*requested_acres_); found != uploaded_shores_.end()) {
                    activate_shoreline(found, true);
                }
                if (ready_shore_ && ready_shore_->acres != requested_acres_) ready_shore_.reset();
                if (shore_acres_ == requested_acres_ || decoding_shore_ == requested_acres_ ||
                    (ready_shore_ && ready_shore_->acres == requested_acres_))
                    pending_shore_.reset();
                else
                    pending_shore_ = requested_acres_;
            }
            if (minimap_) pending_map_.emplace(std::move(*update));
            changed_.notify_all();
        }
        std::optional<ShoreResult> shore;
        std::optional<MapResult> map;
        {
            std::lock_guard lock(mutex_);
            if (ready_shore_ && ready_shore_->acres == requested_acres_ && shore_revision_ != requested_)
                shore = std::exchange(ready_shore_, std::nullopt);
            else if (ready_map_ && ready_map_->revision == requested_)
                map = std::exchange(ready_map_, std::nullopt);
        }
        try {
            if (shore) upload_shoreline(renderer, meshes, *shore);
            else if (map) upload_minimap(renderer, *map);
        } catch (const std::length_error& error) {
            std::cerr << "live island asset unavailable " << error.what() << std::endl;
        }
    }

    void resolve(TypedSceneFrame& frame) {
        const auto icon = [](const auto& sprite) {
            return (sprite.texture & island_layout::minimap_icon_tag) == island_layout::minimap_icon_tag;
        };
        const bool has_map = map_revision_ && std::ranges::any_of(frame.sprites, [&](const auto& sprite) {
            return sprite.texture == (asset_channel::dynamic_bit | map_revision_);
        });
        std::erase_if(frame.sprites, [&](const auto& sprite) {
            if (icon(sprite)) return !has_map || !icons_texture_ || (sprite.texture & island_layout::revision_mask) >= icons_.size();
            return (sprite.texture & asset_channel::dynamic_bit) &&
                   ((sprite.texture & ~asset_channel::dynamic_bit) != map_revision_ || !map_revision_);
        });
        for (auto& sprite : frame.sprites) {
            if (!(sprite.texture & asset_channel::dynamic_bit)) continue;
            if (icon(sprite)) {
                const auto& uv = icons_[sprite.texture & island_layout::revision_mask];
                sprite.texture = *icons_texture_;
                std::ranges::copy(uv, sprite.uv);
                if (traced_icons_ != map_revision_) {
                    std::cout << "live minimap markers placed revision=" << map_revision_ << " frame=" << frame.id << std::endl;
                    traced_icons_ = map_revision_;
                }
                continue;
            }
            sprite.texture = texture_;
            if (traced_map_ != map_revision_) {
                std::cout << "live minimap placed revision=" << map_revision_ << " frame=" << frame.id << std::endl;
                traced_map_ = map_revision_;
            }
        }
        resolve_shoreline(frame);
    }

    std::size_t texture_limit() const noexcept { return texture_limit_; }

private:
    struct MapResult {
        uint32_t revision;
        std::string key;
        Scene scene;
        std::optional<Scene> icons;
    };
    struct ShoreResult {
        ShorelineAcres acres;
        Scene scene;
    };
    using UploadedShores = std::map<ShorelineAcres, std::vector<NativeSceneLiveInstance>>;

    void upload_minimap(OffscreenRenderer& renderer, const MapResult& ready) {
        if (ready.scene.textures.size() != 1) throw std::invalid_argument("invalid cached minimap texture");
        const auto match = uploaded_maps_.find(ready.key);
        if (match != uploaded_maps_.end()) {
            texture_ = match->second;
        } else {
            texture_ = renderer.register_texture(ready.scene.textures.front());
            uploaded_maps_.emplace(ready.key, texture_);
        }
        texture_limit_ = std::max(texture_limit_, size_t(texture_) + 1);
        map_revision_ = ready.revision;
        std::cout << "live minimap registered revision=" << map_revision_ << " texture=" << texture_ << std::endl;
        if (!icons_texture_ && ready.icons && ready.icons->textures.size() == 1 && !ready.icons->sprites.empty() &&
            ready.icons->sprites.size() <= 32) {
            icons_texture_ = renderer.register_texture(ready.icons->textures.front());
            texture_limit_ = std::max(texture_limit_, size_t(*icons_texture_) + 1);
            for (const auto& sprite : ready.icons->sprites) icons_.push_back(sprite.uv);
            std::cout << "live minimap icons registered count=" << icons_.size() << std::endl;
        }
    }

    void upload_shoreline(OffscreenRenderer& renderer, std::vector<MeshUse>& meshes, const ShoreResult& ready) {
        if (ready.scene.instances.size() > NATIVE_SCENE_LIVE_MAX_INSTANCES)
            throw std::length_error("shoreline exceeds the scene instance limit");
        std::vector<NativeSceneLiveInstance> instances;
        if (!ready.scene.meshes.empty()) {
            instances.reserve(ready.scene.instances.size());
            const auto first = renderer.register_asset(ready.scene);
            if (first != meshes.size()) throw std::logic_error("live shoreline mesh IDs are misaligned");
            const auto uses = mesh_uses(ready.scene.meshes);
            meshes.insert(meshes.end(), uses.begin(), uses.end());
            for (const auto& instance : ready.scene.instances) {
                NativeSceneLiveInstance result{first + instance.mesh, {}, {}};
                std::ranges::copy(instance.rgba, result.rgba);
                std::ranges::copy(instance.model, result.model);
                instances.push_back(result);
            }
        }
        activate_shoreline(uploaded_shores_.emplace(ready.acres, std::move(instances)).first, false);
    }

    void activate_shoreline(UploadedShores::const_iterator shore, bool reused) {
        shore_ = &shore->second;
        shore_acres_ = shore->first;
        shore_revision_ = requested_;
        std::cout << "live shoreline " << (reused ? "reused" : "registered") << " revision=" << shore_revision_
                  << " instances=" << shore_->size() << std::endl;
    }

    void resolve_shoreline(TypedSceneFrame& frame) {
        const auto tagged = [](const auto& instance) {
            return (instance.mesh & island_layout::shoreline_tag) == island_layout::shoreline_tag;
        };
        const size_t count = std::ranges::count_if(frame.instances, tagged);
        if (!count) return;
        if (count != 1) throw std::invalid_argument("multiple shoreline revisions in one scene");
        const auto marker = std::ranges::find_if(frame.instances, tagged);
        const auto index = marker - frame.instances.begin();
        const auto revision = marker->mesh & island_layout::revision_mask;
        frame.instances.erase(marker);
        if (!frame.palette_offsets.empty()) frame.palette_offsets.erase(frame.palette_offsets.begin() + index);
        if (!frame.foliage_v.empty()) frame.foliage_v.erase(frame.foliage_v.begin() + index);
        if (!shore_ || revision != shore_revision_ ||
            shore_->size() > NATIVE_SCENE_LIVE_MAX_INSTANCES - frame.instances.size()) return;
        frame.instances.insert(frame.instances.begin() + index, shore_->begin(), shore_->end());
        if (!frame.palette_offsets.empty())
            frame.palette_offsets.insert(frame.palette_offsets.begin() + index, shore_->size(), UINT32_MAX);
        if (!frame.foliage_v.empty())
            frame.foliage_v.insert(frame.foliage_v.begin() + index, shore_->size(), no_foliage);
        if (traced_shore_ != shore_revision_) {
            std::cout << "live shoreline placed revision=" << shore_revision_ << " frame=" << frame.id << std::endl;
            traced_shore_ = shore_revision_;
        }
    }

    MapResult fetch_map(const island_layout::Update& update, std::stop_token stop) const {
        namespace fs = std::filesystem;
        fs::create_directories(cache_);
        const auto job = cache_ / (L"layout-job-" + std::to_wstring(GetCurrentProcessId()) +
                                   L"-" + std::to_wstring(update.revision));
        const auto source = fs::path(job).replace_extension(L".bin");
        const auto result = fs::path(job).replace_extension(L".txt");
        struct Cleanup {
            fs::path source, result;
            ~Cleanup() {
                std::error_code error;
                fs::remove(source, error);
                fs::remove(result, error);
            }
        } cleanup{source, result};
        {
            std::ofstream out(source, std::ios::binary | std::ios::trunc);
            const auto& layout = update.layout;
            out.write(reinterpret_cast<const char*>(layout.tiles.data()), sizeof(layout.tiles));
            out.write(reinterpret_cast<const char*>(layout.acres.data()), sizeof(layout.acres));
            out.write(reinterpret_cast<const char*>(layout.infrastructure.data()), sizeof(layout.infrastructure));
            if (!out)
                throw std::runtime_error("could not pass live island data to the decoder");
        }
        std::wstring command = L"\"" + python_.wstring() + L"\" -m tools.native_scene.stream_minimap";
        const auto path = [&](std::wstring_view flag, const fs::path& value) {
            command += L" " + std::wstring(flag) + L" \"" + value.wstring() + L"\"";
        };
        path(L"--romfs", romfs_);
        path(L"--untiler", untiler_);
        path(L"--cache", cache_);
        path(L"--input", source);
        path(L"--result", result);
        run_asset_decoder(python_, std::move(command), stop);
        std::ifstream response(result);
        std::string key;
        if (!(response >> key) || !frame_stream::valid_digest(key))
            throw std::runtime_error("island asset decoder did not return a cache key");
        auto snapshot = load_snapshot(cache_ / ("map-" + key + ".nxs"));
        std::optional<Scene> icons;
        std::string icon_key;
        if (response >> icon_key && frame_stream::valid_digest(icon_key)) {
            try {
                icons.emplace(load_snapshot(cache_ / ("map-icons-" + icon_key + ".nxs")));
            } catch (const std::exception& error) {
                std::cerr << "live minimap marker cache unavailable " << error.what() << std::endl;
            }
        }
        return {update.revision, std::move(key), std::move(snapshot), std::move(icons)};
    }

    void decode_maps(std::stop_token stop) {
        while (!stop.stop_requested()) {
            std::optional<island_layout::Update> next;
            {
                std::unique_lock lock(mutex_);
                if (!changed_.wait(lock, stop, [&] { return pending_map_.has_value(); })) return;
                next = std::exchange(pending_map_, std::nullopt);
            }
            try {
                auto asset = fetch_map(*next, stop);
                std::lock_guard lock(mutex_);
                ready_map_.emplace(std::move(asset));
            } catch (const std::exception& error) {
                if (!stop.stop_requested()) std::cerr << "live minimap unavailable " << error.what() << std::endl;
            }
        }
    }

    void decode_shores(std::stop_token stop) {
        std::optional<GameShoreline> resources;
        while (!stop.stop_requested()) {
            ShorelineAcres next;
            {
                std::unique_lock lock(mutex_);
                if (!changed_.wait(lock, stop, [&] { return pending_shore_.has_value(); })) return;
                decoding_shore_ = std::exchange(pending_shore_, std::nullopt);
                next = *decoding_shore_;
            }
            std::optional<ShoreResult> result;
            try {
                if (!resources) resources.emplace(romfs_);
                auto scene = resources->compose(next, stop);
                if (stop.stop_requested()) return;
                std::ostringstream trace;
                trace << "live shoreline decoded in C++ meshes=" << scene.meshes.size()
                      << " instances=" << scene.instances.size() << '\n';
                std::cout << trace.str() << std::flush;
                result.emplace(ShoreResult{next, std::move(scene)});
            } catch (const std::exception& error) {
                if (!stop.stop_requested()) std::cerr << "live shoreline unavailable " << error.what() << std::endl;
            }
            std::lock_guard lock(mutex_);
            decoding_shore_.reset();
            if (result && requested_acres_ == next) ready_shore_ = std::move(result);
        }
    }

    island_layout::Mailbox mailbox_;
    std::filesystem::path romfs_, cache_, python_, untiler_;
    bool minimap_, shoreline_;
    std::mutex mutex_;
    std::condition_variable_any changed_;
    std::optional<island_layout::Update> pending_map_;
    std::optional<MapResult> ready_map_;
    std::optional<ShorelineAcres> pending_shore_, decoding_shore_;
    std::optional<ShoreResult> ready_shore_;
    std::map<std::string, uint32_t> uploaded_maps_;
    std::optional<uint32_t> icons_texture_;
    std::vector<std::array<float, 4>> icons_;
    UploadedShores uploaded_shores_;
    std::optional<ShorelineAcres> requested_acres_, shore_acres_;
    const std::vector<NativeSceneLiveInstance>* shore_{};
    uint32_t requested_{}, texture_{}, map_revision_{}, traced_map_{}, traced_icons_{}, shore_revision_{}, traced_shore_{};
    size_t texture_limit_{};
    std::jthread map_worker_, shore_worker_;
};

}  // namespace native_scene
