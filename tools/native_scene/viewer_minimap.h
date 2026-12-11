#pragma once

#include "asset_decoder_process.h"
#include "island_layout_channel.h"
#include "render.h"
#include "viewer_playback.h"

#include <condition_variable>
#include <deque>
#include <fstream>
#include <iostream>
#include <map>
#include <mutex>
#include <thread>

namespace native_scene {

class LiveIslandLayout {
public:
    LiveIslandLayout(std::wstring_view channel, const std::array<std::filesystem::path, 4>& paths,
                     bool minimap, bool shoreline)
        : mailbox_(channel, false), romfs_(paths[0]), cache_(paths[1]), python_(paths[2]), untiler_(paths[3]),
          minimap_(minimap), shoreline_(shoreline), worker_([this](std::stop_token stop) { decode(stop); }) {}

    void poll(OffscreenRenderer& renderer, std::vector<MeshUse>& meshes) {
        if (auto update = mailbox_.updated(requested_)) {
            requested_ = update->revision;
            if (shoreline_) requested_acres_ = update->layout.acres;
            const bool changed_shore = shoreline_ && shore_acres_ != requested_acres_;
            if (shoreline_ && !changed_shore) shore_revision_ = requested_;
            if (minimap_ || changed_shore) {
                std::lock_guard lock(mutex_);
                pending_.emplace(Job{std::move(*update), changed_shore});
                changed_.notify_one();
            }
        }
        std::optional<Decoded> ready;
        {
            std::lock_guard lock(mutex_);
            if (!ready_.empty()) {
                ready.emplace(std::move(ready_.front()));
                ready_.pop_front();
            }
        }
        if (!ready) return;
        try {
            if (ready->shoreline) {
                if (ready->acres == requested_acres_ && shore_revision_ != requested_)
                    upload_shoreline(renderer, meshes, *ready);
            } else if (ready->revision == requested_) {
                upload_minimap(renderer, *ready);
            }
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
    using Acres = decltype(island_layout::Layout::acres);
    struct Job {
        island_layout::Update update;
        bool shoreline;
    };
    struct Decoded {
        uint32_t revision;
        bool shoreline;
        Acres acres;
        std::string key;
        Scene scene;
        std::optional<Scene> icons;
    };

    void upload_minimap(OffscreenRenderer& renderer, const Decoded& ready) {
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

    void upload_shoreline(OffscreenRenderer& renderer, std::vector<MeshUse>& meshes, const Decoded& ready) {
        const auto match = uploaded_shores_.find(ready.key);
        if (match != uploaded_shores_.end()) {
            shore_ = &match->second;
        } else {
            if (ready.scene.instances.size() > NATIVE_SCENE_LIVE_MAX_INSTANCES)
                throw std::invalid_argument("cached shoreline exceeds the scene instance limit");
            const auto first = renderer.register_asset(ready.scene);
            if (first != meshes.size()) throw std::logic_error("live shoreline mesh IDs are misaligned");
            const auto uses = mesh_uses(ready.scene.meshes);
            meshes.insert(meshes.end(), uses.begin(), uses.end());
            std::vector<NativeSceneLiveInstance> instances;
            instances.reserve(ready.scene.instances.size());
            for (const auto& instance : ready.scene.instances) {
                NativeSceneLiveInstance result{first + instance.mesh, {}, {}};
                std::ranges::copy(instance.rgba, result.rgba);
                std::ranges::copy(instance.model, result.model);
                instances.push_back(result);
            }
            shore_ = &uploaded_shores_.emplace(ready.key, std::move(instances)).first->second;
        }
        shore_acres_ = ready.acres;
        shore_revision_ = requested_;
        std::cout << "live shoreline registered revision=" << shore_revision_ << " instances=" << shore_->size()
                  << std::endl;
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

    Decoded fetch(const island_layout::Update& update, bool shoreline, std::stop_token stop) const {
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
            if (!shoreline) out.write(reinterpret_cast<const char*>(layout.tiles.data()), sizeof(layout.tiles));
            out.write(reinterpret_cast<const char*>(layout.acres.data()), sizeof(layout.acres));
            if (!shoreline)
                out.write(reinterpret_cast<const char*>(layout.infrastructure.data()), sizeof(layout.infrastructure));
            if (!out)
                throw std::runtime_error("could not pass live island data to the decoder");
        }
        std::wstring command = L"\"" + python_.wstring() + L"\" -m tools.native_scene.";
        command += shoreline ? L"stream_shoreline" : L"stream_minimap";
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
        auto snapshot = load_snapshot(cache_ / ((shoreline ? "shore-" : "map-") + key + ".nxs"));
        std::optional<Scene> icons;
        std::string icon_key;
        if (!shoreline && response >> icon_key && frame_stream::valid_digest(icon_key)) {
            try {
                icons.emplace(load_snapshot(cache_ / ("map-icons-" + icon_key + ".nxs")));
            } catch (const std::exception& error) {
                std::cerr << "live minimap marker cache unavailable " << error.what() << std::endl;
            }
        }
        return {update.revision, shoreline, update.layout.acres, std::move(key), std::move(snapshot), std::move(icons)};
    }

    void decode(std::stop_token stop) {
        while (!stop.stop_requested()) {
            std::optional<Job> next;
            {
                std::unique_lock lock(mutex_);
                if (!changed_.wait(lock, stop, [&] { return pending_.has_value(); })) return;
                next = std::exchange(pending_, std::nullopt);
            }
            for (bool shoreline : {true, false}) {
                if (stop.stop_requested() || (shoreline ? !next->shoreline : !minimap_)) continue;
                try {
                    auto asset = fetch(next->update, shoreline, stop);
                    std::lock_guard lock(mutex_);
                    ready_.push_back(std::move(asset));
                } catch (const std::exception& error) {
                    std::cerr << "live island asset unavailable " << error.what() << std::endl;
                }
            }
        }
    }

    island_layout::Mailbox mailbox_;
    std::filesystem::path romfs_, cache_, python_, untiler_;
    bool minimap_, shoreline_;
    std::mutex mutex_;
    std::condition_variable_any changed_;
    std::optional<Job> pending_;
    std::deque<Decoded> ready_;
    std::map<std::string, uint32_t> uploaded_maps_;
    std::optional<uint32_t> icons_texture_;
    std::vector<std::array<float, 4>> icons_;
    std::map<std::string, std::vector<NativeSceneLiveInstance>> uploaded_shores_;
    std::optional<Acres> requested_acres_, shore_acres_;
    const std::vector<NativeSceneLiveInstance>* shore_{};
    uint32_t requested_{}, texture_{}, map_revision_{}, traced_map_{}, traced_icons_{}, shore_revision_{}, traced_shore_{};
    size_t texture_limit_{};
    std::jthread worker_;
};

}  // namespace native_scene
