#pragma once

#include "game_asset.h"
#include "home_room_probe_scene.h"

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <iostream>
#include <list>
#include <mutex>
#include <optional>
#include <set>
#include <syncstream>
#include <thread>

namespace native_scene {

class LiveHomeRoomProbeAssets {
public:
    explicit LiveHomeRoomProbeAssets(const std::filesystem::path& romfs)
        : romfs_(romfs), worker_([this](std::stop_token stop) { decode(stop); }) {}

    void request(const HomeRoomProbeScene* scene) {
        const auto stamp = scene ? std::pair{scene->room_identity, scene->revision} : std::pair<uint64_t, uint64_t>{};
        if (stamp == stamp_) return;
        stamp_ = stamp;
        std::set<HomeRoomProbeSurfaceKey> wanted;
        if (scene) {
            for (const auto& asset : scene->assets)
                wanted.insert({std::string(home_room_probe_name(asset.model)), std::string(home_room_probe_name(asset.finish)),
                               asset.shape, scene->room_size});
        }
        {
            std::lock_guard lock(mutex_);
            active_.swap(wanted);
            const auto stale = [&](const auto& key) {
                if (active_.contains(key)) return false;
                requested_.erase(key);
                return true;
            };
            std::erase_if(pending_, stale);
            std::erase_if(ready_, [&](const auto& result) { return stale(result.key); });
            for (const auto& key : active_)
                if (requested_.insert(key).second) pending_.push_back(key);
        }
        changed_.notify_one();
    }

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
            renderer.register_home_room_probe_surface(result->key, result->surface);
        } catch (const std::exception& error) {
            log_unavailable(result->key, error.what());
        }
    }

private:
    struct Result {
        HomeRoomProbeSurfaceKey key;
        HomeRoomProbeSurface surface;
    };

    static void log_unavailable(const HomeRoomProbeSurfaceKey& key, std::string_view reason) {
        std::osyncstream(std::cerr) << "live home room probe unavailable " << key.model << ' ' << key.finish
                                   << " shape=" << key.shape << ' ' << reason << '\n';
    }

    GameAssetArchive archive(std::string_view name) {
        const auto cached = std::ranges::find(archives_, name, &ArchiveEntry::first);
        if (cached != archives_.end()) {
            archives_.splice(archives_.begin(), archives_, cached);
            return archives_.front().second;
        }

        GameAssetArchive opened(romfs_, name);
        constexpr size_t budget = 64ull << 20;
        const auto size = opened.storage_bytes();
        if (size <= budget) {
            while (archive_bytes_ > budget - size) {
                archive_bytes_ -= archives_.back().second.storage_bytes();
                archives_.pop_back();
            }
            archives_.emplace_front(name, opened);
            archive_bytes_ += size;
        }
        return opened;
    }

    void decode(std::stop_token stop) {
        while (!stop.stop_requested()) {
            HomeRoomProbeSurfaceKey key;
            {
                std::unique_lock lock(mutex_);
                if (!changed_.wait(lock, stop, [&] { return !pending_.empty() && ready_.size() < 4; })) return;
                key = std::move(pending_.front());
                pending_.pop_front();
            }

            std::optional<HomeRoomProbeSurface> surface;
            try {
                const auto model = archive(key.model);
                const auto finish = archive(key.finish);
                const auto shared = archive("RoomTexShareTexture");
                surface = model.home_room_probe_surface(key, finish, shared);
                if (!surface) log_unavailable(key, "unsupported authored surface");
            } catch (const std::exception& error) {
                log_unavailable(key, error.what());
            }

            std::lock_guard lock(mutex_);
            if (!active_.contains(key)) requested_.erase(key);
            else if (surface) ready_.push_back({std::move(key), std::move(*surface)});
        }
    }

    using ArchiveEntry = std::pair<std::string, GameAssetArchive>;
    std::filesystem::path romfs_;
    std::list<ArchiveEntry> archives_;
    size_t archive_bytes_{};
    std::pair<uint64_t, uint64_t> stamp_{};
    std::mutex mutex_;
    std::condition_variable_any changed_;
    std::set<HomeRoomProbeSurfaceKey> active_, requested_;
    std::deque<HomeRoomProbeSurfaceKey> pending_;
    std::deque<Result> ready_;
    std::jthread worker_;
};

}  // namespace native_scene
