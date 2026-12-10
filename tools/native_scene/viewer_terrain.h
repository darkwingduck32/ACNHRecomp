#pragma once

#include "asset_decoder_process.h"
#include "render.h"
#include "viewer_playback.h"

#include <condition_variable>
#include <fstream>
#include <iostream>
#include <mutex>
#include <thread>

namespace native_scene {

class LiveTerrain {
public:
    LiveTerrain(const std::array<std::filesystem::path, 4>& paths, std::filesystem::path manifest, size_t bootstrap_meshes)
        : romfs_(paths[0]), cache_(paths[1]), python_(paths[2]), manifest_(std::move(manifest)),
          resident_(read_count(manifest_, bootstrap_meshes), UINT32_MAX), requested_(resident_.size()),
          worker_([this](std::stop_token stop) { decode(stop); }) {}

    void poll(OffscreenRenderer& renderer, std::vector<MeshUse>& meshes) {
        Batch ready;
        {
            std::lock_guard lock(mutex_);
            ready.ids.swap(ready_.ids);
            ready.meshes.swap(ready_.meshes);
        }
        if (ready.ids.empty()) return;
        try {
            const auto first = renderer.register_terrain(ready.meshes, ready.ids);
            if (first != meshes.size()) throw std::logic_error("live terrain mesh IDs are misaligned");
            for (size_t i = 0; i < ready.ids.size(); ++i) {
                const auto slot = ready.ids[i];
                const auto material = meshes[slot];
                meshes.push_back(material);
                resident_[slot] = first + static_cast<uint32_t>(i);
            }
            std::cout << "live terrain registered sections=" << ready.ids.size() << std::endl;
        } catch (const std::length_error& error) {
            std::cerr << "live terrain unavailable " << error.what() << std::endl;
        }
    }

    void resolve(TypedSceneFrame& frame) {
        std::vector<uint32_t> new_ids;
        size_t write = 0, loaded = 0;
        for (size_t read = 0; read < frame.instances.size(); ++read) {
            auto instance = frame.instances[read];
            if (instance.mesh < resident_.size()) {
                const uint32_t original = instance.mesh;
                instance.mesh = resident_[original];
                if (instance.mesh == UINT32_MAX) {
                    if (!requested_[original]) {
                        requested_[original] = true;
                        new_ids.push_back(original);
                    }
                    continue;
                }
                ++loaded;
            }
            frame.instances[write] = instance;
            if (!frame.palette_offsets.empty()) frame.palette_offsets[write] = frame.palette_offsets[read];
            if (!frame.foliage_v.empty()) frame.foliage_v[write] = frame.foliage_v[read];
            ++write;
        }
        if (write != frame.instances.size()) {
            frame.instances.resize(write);
            if (!frame.palette_offsets.empty()) frame.palette_offsets.resize(write);
            if (!frame.foliage_v.empty()) frame.foliage_v.resize(write);
        }
        if (!new_ids.empty()) {
            std::lock_guard lock(mutex_);
            pending_.insert(pending_.end(), new_ids.begin(), new_ids.end());
            changed_.notify_one();
        }
        if (loaded && !reported_) {
            reported_ = true;
            std::cout << "live terrain placed frame=" << frame.id << " instances=" << loaded << std::endl;
        }
    }

private:
    struct Batch {
        std::vector<uint32_t> ids;
        std::vector<Mesh> meshes;
    };

    static size_t read_count(const std::filesystem::path& manifest, size_t bootstrap_meshes) {
        std::ifstream input(manifest);
        std::string row;
        size_t count = 0;
        while (std::getline(input, row)) {
            if (row.empty() || ++count > 4096) throw std::invalid_argument("invalid terrain source manifest");
        }
        if (!count || count > bootstrap_meshes) throw std::invalid_argument("terrain source manifest differs from the bootstrap");
        return count;
    }

    Batch fetch(std::vector<uint32_t> ids, std::stop_token stop) const {
        namespace fs = std::filesystem;
        fs::create_directories(cache_);
        const auto job = cache_ / (L"terrain-job-" + std::to_wstring(GetCurrentProcessId()));
        const auto request = fs::path(job).replace_extension(L".request");
        const auto result = fs::path(job).replace_extension(L".result");
        struct Cleanup {
            fs::path request, result;
            ~Cleanup() {
                std::error_code error;
                fs::remove(request, error);
                fs::remove(result, error);
            }
        } cleanup{request, result};
        std::ranges::sort(ids);
        {
            std::ofstream out(request, std::ios::trunc);
            for (uint32_t id : ids) out << id << '\n';
            if (!out) throw std::runtime_error("could not pass terrain IDs to the decoder");
        }
        std::wstring command = L"\"" + python_.wstring() + L"\" -m tools.native_scene.stream_terrain";
        const auto path = [&](std::wstring_view flag, const fs::path& value) {
            command += L" " + std::wstring(flag) + L" \"" + value.wstring() + L"\"";
        };
        path(L"--romfs", romfs_);
        path(L"--manifest", manifest_);
        path(L"--cache", cache_);
        path(L"--request", request);
        path(L"--result", result);
        run_asset_decoder(python_, std::move(command), stop);
        std::ifstream response(result);
        Batch ready;
        for (uint32_t id : ids) {
            uint32_t received{};
            std::string digest;
            if (!(response >> received >> digest) || received != id || !frame_stream::valid_digest(digest))
                throw std::runtime_error("terrain decoder returned the wrong mesh key");
            auto snapshot = load_snapshot(cache_ / ("terrain-" + digest + ".nxs"));
            if (snapshot.meshes.size() != 1) throw std::invalid_argument("invalid cached terrain geometry");
            ready.meshes.push_back(std::move(snapshot.meshes.front()));
            ready.ids.push_back(id);
        }
        return ready;
    }

    void decode(std::stop_token stop) {
        while (!stop.stop_requested()) {
            std::vector<uint32_t> ids;
            {
                std::unique_lock lock(mutex_);
                if (!changed_.wait(lock, stop, [&] { return !pending_.empty(); })) return;
                pending_.swap(ids);
            }
            try {
                auto ready = fetch(std::move(ids), stop);
                std::lock_guard lock(mutex_);
                ready_.ids.insert(ready_.ids.end(), ready.ids.begin(), ready.ids.end());
                ready_.meshes.insert(ready_.meshes.end(), std::make_move_iterator(ready.meshes.begin()),
                                     std::make_move_iterator(ready.meshes.end()));
            } catch (const std::exception& error) {
                std::cerr << "live terrain unavailable " << error.what() << std::endl;
            }
        }
    }

    std::filesystem::path romfs_, cache_, python_, manifest_;
    std::vector<uint32_t> resident_;
    std::vector<bool> requested_;
    bool reported_{};
    std::mutex mutex_;
    std::condition_variable_any changed_;
    std::vector<uint32_t> pending_;
    Batch ready_;
    std::jthread worker_;
};

}  // namespace native_scene
