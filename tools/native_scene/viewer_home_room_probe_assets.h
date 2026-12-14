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
#include <variant>

namespace native_scene {

class LiveHomeRoomProbeAssets {
public:
    explicit LiveHomeRoomProbeAssets(const std::filesystem::path& romfs)
        : romfs_(romfs), worker_([this](std::stop_token stop) { decode(stop); }) {}

    void request(const HomeRoomProbeScene* scene) {
        const auto stamp = scene ? std::pair{scene->room_identity, scene->revision} : std::pair<uint64_t, uint64_t>{};
        if (stamp == stamp_) return;
        stamp_ = stamp;
        std::set<Job> wanted;
        if (scene) {
            for (const auto& asset : scene->assets)
                wanted.insert({home_room_probe_asset_kind(asset),
                    {{std::string(home_room_probe_name(asset.model)), std::string(home_room_probe_name(asset.finish)),
                      asset.shape, scene->room_size, asset.floor_ao}, std::string(home_room_probe_name(asset.auxiliary_finish))},
                    asset.environment_binding});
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
            std::erase_if(ready_, [&](const auto& result) { return stale(result.job); });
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
            if (auto* finish = std::get_if<HomeRoomProbeSurface>(&result->source))
                renderer.register_home_room_probe_surface(result->job.key.section, *finish);
            else if (auto* shell = std::get_if<HomeRoomProbeShellSource>(&result->source))
                renderer.register_home_room_probe_shell(result->job.key, *shell);
            else if (auto* environment = std::get_if<HomeRoomProbeEnvironmentSource>(&result->source))
                renderer.register_home_room_probe_environment(result->job.environment_binding, *environment);
            else
                renderer.register_home_room_probe_black(std::get<RoomProbeProxySource>(result->source));
        } catch (const std::exception& error) {
            log_unavailable(result->job.key.section, error.what());
        }
    }

private:
    struct Job {
        HomeRoomProbeAssetKind kind;
        HomeRoomProbeShellKey key;
        uint32_t environment_binding{};
        auto operator<=>(const Job&) const = default;
    };

    using Source = std::variant<HomeRoomProbeSurface, HomeRoomProbeShellSource, HomeRoomProbeEnvironmentSource, RoomProbeProxySource>;
    struct Result { Job job; Source source; };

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

    std::optional<Source> decode_one(const Job& job) {
        const auto& key = job.key.section;
        const auto model = archive(key.model);
        if (job.kind == HomeRoomProbeAssetKind::black) {
            if (auto source = model.room_probe_black_vr()) return std::move(*source);
            return {};
        }
        if (job.kind == HomeRoomProbeAssetKind::environment) {
            if (auto source = model.home_room_probe_environment(job.environment_binding)) return std::move(*source);
            return {};
        }
        if (job.kind == HomeRoomProbeAssetKind::finish) {
            const auto finish = archive(key.finish);
            const auto shared = archive("RoomTexShareTexture");
            if (auto source = model.home_room_probe_surface(key, finish, shared)) return std::move(*source);
            return {};
        }
        if (job.kind == HomeRoomProbeAssetKind::shell) {
            const auto finish = key.finish.empty() ? std::nullopt : std::optional{archive(key.finish)};
            const auto ceiling = job.key.ceiling_finish.empty() ? std::nullopt : std::optional{archive(job.key.ceiling_finish)};
            const auto shared = ceiling || key.model == "RoomMdlEntranceBothCover" || key.model == "RoomMdlEntranceNml2m" ?
                std::optional{archive("RoomTexShareTexture")} : std::nullopt;
            if (auto source = model.home_room_probe_shell(job.key, shared ? &*shared : nullptr, finish ? &*finish : nullptr,
                                                         ceiling ? &*ceiling : nullptr)) return std::move(*source);
        }
        return {};
    }

    void decode(std::stop_token stop) {
        while (!stop.stop_requested()) {
            Job job{};
            {
                std::unique_lock lock(mutex_);
                if (!changed_.wait(lock, stop, [&] { return !pending_.empty() && ready_.size() < 4; })) return;
                job = std::move(pending_.front());
                pending_.pop_front();
            }

            std::optional<Source> source;
            try {
                source = decode_one(job);
                if (!source) log_unavailable(job.key.section, "unsupported authored surface");
            } catch (const std::exception& error) {
                log_unavailable(job.key.section, error.what());
            }

            std::lock_guard lock(mutex_);
            if (!active_.contains(job)) requested_.erase(job);
            else if (source) ready_.push_back({std::move(job), std::move(*source)});
        }
    }

    using ArchiveEntry = std::pair<std::string, GameAssetArchive>;
    std::filesystem::path romfs_;
    std::list<ArchiveEntry> archives_;
    size_t archive_bytes_{};
    std::pair<uint64_t, uint64_t> stamp_{};
    std::mutex mutex_;
    std::condition_variable_any changed_;
    std::set<Job> active_, requested_;
    std::deque<Job> pending_;
    std::deque<Result> ready_;
    std::jthread worker_;
};

}  // namespace native_scene
