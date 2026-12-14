#pragma once

#include "game_asset.h"
#include "home_room_probe_scene.h"
#include "room_probe_scene.h"
#include "sky_capture/room_probe_extended_profile.h"
#include "sky_capture/room_probe_opaque_ranges.h"

#include <algorithm>
#include <compare>
#include <condition_variable>
#include <deque>
#include <exception>
#include <filesystem>
#include <iostream>
#include <list>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <syncstream>
#include <thread>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

namespace native_scene {

// The viewer requests immutable source sections and uploads on the render thread.
// The original scene packet remains the renderer's complete coverage requirement.
class LiveRoomProbeAssets {
public:
    explicit LiveRoomProbeAssets(const std::filesystem::path& romfs)
        : romfs_(romfs), worker_([this](std::stop_token stop) { decode(stop); }) {}

    void request(const RoomProbeScene* scene, const HomeRoomProbeScene* home = nullptr) {
        const auto stamp = home ? std::tuple{home->room_identity, home->revision, true} :
                           scene ? std::tuple{scene->room_identity, scene->revision, false} :
                                   std::tuple<uint64_t, uint64_t, bool>{};
        if (stamp == stamp_) return;
        if ((scene && !valid_room_probe_scene(*scene)) || (home && !valid_home_room_probe_scene(*home))) return;
        std::set<Key> demanded;
        std::vector<Key> priority;
        if (home) {
            for (const auto& asset : home->assets) {
                const std::string model(home_room_probe_name(asset.model));
                Key key{model, model, static_cast<uint16_t>(asset.shape),
                        std::string(home_room_probe_name(asset.finish)), home->room_size};
                if (demanded.insert(key).second) priority.push_back(std::move(key));
            }
        } else if (scene) {
            std::set<std::pair<uint32_t, uint16_t>> seen;
            for (const auto& face : scene->faces) {
                for (const auto& range : face.ranges) {
                    // Room probe materials use the original LOD-zero geometry.
                    if (range.lod != 0 || !seen.emplace(range.model, range.shape).second) continue;
                    const auto& source = scene->models[range.model];
                    Key key{std::string(RoomProbeSceneModel::name(source.archive)),
                            std::string(RoomProbeSceneModel::name(source.model)), range.shape};
                    if (room_probe_window_section_index(key.archive, key.model, key.shape))
                        key.shape = room_probe_window_first_shape;
                    if (demanded.insert(key).second) priority.push_back(std::move(key));
                }
            }
        }
        {
            std::lock_guard lock(mutex_);
            active_.swap(demanded);
            if (visit(stamp_) != visit(stamp)) {
                for (const auto& key : failed_) known_.erase(key);
                failed_.clear();
            }
            const auto stale = [&](const Key& key) {
                if (active_.contains(key)) return false;
                known_.erase(key);
                return true;
            };
            std::erase_if(pending_, stale);
            std::erase_if(ready_, [&](const auto& result) { return stale(result.key); });
            for (auto& key : priority)
                if (known_.insert(key).second) pending_.push_back(std::move(key));
            stamp_ = stamp;
        }
        changed_.notify_one();
    }

    // Call once per viewer frame after foreground asset admission. The writer's
    // initial GPU registration can wait for an upload, so drain one section only.
    template<class Renderer>
    void poll(Renderer& renderer) {
        std::optional<Result> result;
        {
            std::lock_guard lock(mutex_);
            if (ready_.empty()) return;
            result.emplace(std::move(ready_.front()));
            ready_.pop_front();
        }
        changed_.notify_one();
        try {
            const auto& key = result->key;
            if (auto* home = std::get_if<HomeRoomProbeSurface>(&result->asset))
                renderer.register_home_room_probe_surface({key.model, key.finish, key.shape, key.room_size}, *home);
            else if (auto* windows = std::get_if<Windows>(&result->asset))
                renderer.register_room_probe_scene_windows(windows->source, std::move(windows->submeshes));
            else if (auto* grass = std::get_if<RoomProbeGrassSource>(&result->asset))
                renderer.register_room_probe_scene_grass({key.archive, key.model, key.shape}, *grass);
            else if (auto* road = std::get_if<RoomProbeSoilRoadSource>(&result->asset))
                renderer.register_room_probe_scene_soil_road({key.archive, key.model, key.shape}, *road);
            else if (auto* fringe = std::get_if<RoomProbeCliffFringeSource>(&result->asset))
                renderer.register_room_probe_scene_cliff_fringe({key.archive, key.model, key.shape}, *fringe);
            else if (auto* proc_grass = std::get_if<RoomProbeProcGrassSource>(&result->asset))
                renderer.register_room_probe_scene_proc_grass({key.archive, key.model, key.shape}, *proc_grass);
            else if (auto* grass_xlu = std::get_if<RoomProbeGrassXluSource>(&result->asset))
                renderer.register_room_probe_scene_grass_xlu({key.archive, key.model, key.shape}, *grass_xlu);
            else {
                auto& material = std::get<Material>(result->asset);
                renderer.register_room_probe_scene_material(RoomProbeOpaqueAssetKey{key.archive, key.model, key.shape},
                                                            material.source, std::move(material.submeshes));
            }
        } catch (const std::exception& error) {
            std::lock_guard lock(mutex_);
            failed_.insert(result->key);
            log_unavailable(result->key, error);
        }
    }

private:
    struct Key {
        std::string archive, model;
        uint16_t shape;
        std::string finish;
        std::array<uint16_t, 2> room_size{};

        auto operator<=>(const Key&) const = default;
    };

    struct Material {
        RoomProbeOpaqueSource source;
        RoomProbeSubmeshes submeshes;
    };

    struct Windows {
        RoomProbeWindowAsset source;
        std::array<RoomProbeSubmeshes, room_probe_window_shapes.size()> submeshes;
    };

    struct Result {
        Key key;
        std::variant<Material, Windows, RoomProbeGrassSource, RoomProbeSoilRoadSource, RoomProbeCliffFringeSource,
                     RoomProbeProcGrassSource, RoomProbeGrassXluSource, HomeRoomProbeSurface> asset;
    };

    static constexpr size_t ready_limit = 4;
    static constexpr size_t archive_limit = 64ull << 20;

    GameAssetArchive open_archive(std::string_view name) {
        const auto item = std::ranges::find(archives_, name, &ArchiveEntry::first);
        if (item != archives_.end()) {
            archives_.splice(archives_.begin(), archives_, item);
            return archives_.front().second;
        }
        GameAssetArchive archive(romfs_, name);
        const auto bytes = archive.storage_bytes();
        if (bytes <= archive_limit) {
            while (archive_bytes_ > archive_limit - bytes) {
                archive_bytes_ -= archives_.back().second.storage_bytes();
                archives_.pop_back();
            }
            archives_.emplace_front(name, archive);
            archive_bytes_ += bytes;
        }
        return archive;
    }

    std::optional<Result> decode_one(const Key& key) {
        try {
            const auto archive = open_archive(key.archive);
            if (!key.finish.empty()) {
                const auto finish = open_archive(key.finish);
                const auto shared = open_archive("RoomTexShareTexture");
                auto source = archive.home_room_probe_surface({key.model, key.finish, key.shape, key.room_size},
                                                              finish, shared);
                if (!source) return {};
                return Result{key, std::move(*source)};
            }
            if (room_probe_window_section_index(key.archive, key.model, key.shape)) {
                auto original = archive.room_probe_windows(open_archive(room_probe_window_texture_archive));
                if (!original) return {};
                Windows windows{std::move(*original), {}};
                for (uint32_t section = 0; section < windows.submeshes.size(); ++section) {
                    auto submeshes = archive.room_probe_submeshes(key.model, room_probe_window_first_shape + section, 0);
                    if (!submeshes || submeshes->index_count != windows.source.sections[section].indices.size()) return {};
                    windows.submeshes[section] = std::move(*submeshes);
                }
                return Result{key, std::move(windows)};
            }
            if (room_probe_grass_section(key.archive, key.model, key.shape)) {
                auto source = archive.room_probe_grass(key.model, key.shape,
                    [this](std::string_view name) { return open_archive(name); });
                if (!source) return {};
                return Result{key, std::move(*source)};
            }
            if (room_probe_soil_road_key(key.archive, key.model, key.shape)) {
                auto source = archive.room_probe_soil_road(key.model, key.shape,
                    [this](std::string_view name) { return open_archive(name); });
                if (!source) return {};
                return Result{key, std::move(*source)};
            }
            if (!room_probe_cliff_fringe_shape(key.archive, key.model, key.shape).empty()) {
                auto source = archive.room_probe_cliff_fringe(key.model, key.shape,
                    [this](std::string_view name) { return open_archive(name); });
                if (!source) return {};
                return Result{key, std::move(*source)};
            }
            if (room_probe_proc_grass_section(key.archive, key.model, key.shape)) {
                auto source = archive.room_probe_proc_grass(key.model, key.shape,
                    [this](std::string_view name) { return open_archive(name); });
                if (!source) return {};
                return Result{key, std::move(*source)};
            }
            if (room_probe_grass_xlu_shape(key.archive, key.model, key.shape)) {
                auto source = archive.room_probe_grass_xlu(key.model, key.shape,
                    [this](std::string_view name) { return open_archive(name); });
                if (!source) return {};
                return Result{key, std::move(*source)};
            }
            const auto profile = room_probe_extended_profile({key.archive, key.model, key.shape});
            auto source = archive.room_probe_opaque(key.model, key.shape, profile,
                [this](std::string_view name) { return open_archive(name); });
            if (!source) return {};
            auto submeshes = archive.room_probe_submeshes(key.model, key.shape, 0);
            if (!submeshes || submeshes->index_count != source->geometry.indices.size()) return {};
            return Result{key, Material{std::move(*source), std::move(*submeshes)}};
        } catch (const std::exception& error) {
            log_unavailable(key, error);
            return {};
        }
    }

    void decode(std::stop_token stop) {
        while (!stop.stop_requested()) {
            Key key;
            std::pair<uint64_t, bool> request_visit;
            {
                std::unique_lock lock(mutex_);
                if (!changed_.wait(lock, stop, [&] { return ready_.size() < ready_limit && !pending_.empty(); })) return;
                key = std::move(pending_.front());
                pending_.pop_front();
                request_visit = visit(stamp_);
            }
            auto result = decode_one(key);
            std::lock_guard lock(mutex_);
            if (!active_.contains(key)) known_.erase(key);
            else if (result) ready_.push_back(std::move(*result));
            else if (visit(stamp_) != request_visit) pending_.push_back(std::move(key));
            else failed_.insert(std::move(key));
        }
    }

    static void log_unavailable(const Key& key, const std::exception& error) {
        std::osyncstream(std::cerr) << "live room probe source " << key.archive << '/' << key.model
                                   << " shape=" << key.shape << " unavailable " << error.what() << '\n';
    }

    using ArchiveEntry = std::pair<std::string, GameAssetArchive>;
    std::filesystem::path romfs_;
    std::list<ArchiveEntry> archives_;
    size_t archive_bytes_{};
    using Stamp = std::tuple<uint64_t, uint64_t, bool>;

    static std::pair<uint64_t, bool> visit(const Stamp& stamp) {
        return {std::get<0>(stamp), std::get<2>(stamp)};
    }

    Stamp stamp_{};
    std::mutex mutex_;
    std::condition_variable_any changed_;
    std::set<Key> active_, known_, failed_;
    std::deque<Key> pending_;
    std::deque<Result> ready_;
    std::jthread worker_;
};

}  // namespace native_scene
