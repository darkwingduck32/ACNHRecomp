#pragma once

#include "asset_decoder_process.h"
#include "render.h"
#include "viewer_playback.h"

#include <condition_variable>
#include <deque>
#include <sstream>
#include <fstream>
#include <iostream>
#include <mutex>
#include <numeric>
#include <thread>

namespace native_scene {

class LiveTerrain {
public:
    LiveTerrain(const std::array<std::filesystem::path, 4>& paths, std::filesystem::path manifest, size_t bootstrap_meshes, bool world = false)
        : romfs_(paths[0]), cache_(paths[1]), python_(paths[2]), manifest_(std::move(manifest)), untiler_(paths[3]),
          selected_(read_slots(manifest_, bootstrap_meshes)), resident_(selected_.size(), UINT32_MAX),
          requested_(resident_.size()), world_(world),
          worker_([this](std::stop_token stop) { decode(stop); }) {}

    void poll(OffscreenRenderer& renderer, std::vector<MeshUse>& meshes) {
        Batch ready;
        Scene world;
        {
            std::lock_guard lock(mutex_);
            size_t texture_bytes = 0;
            while (!ready_.empty()) {
                auto& next = ready_.front();
                const auto bytes = std::accumulate(next.textures.begin(), next.textures.end(), size_t{0},
                    [](size_t total, const Texture& texture) { return total + texture.rgba.size(); });
                if (!ready.ids.empty() && texture_bytes + bytes > (16ull << 20)) break;
                ready.ids.push_back(next.id);
                const auto first_texture = static_cast<uint32_t>(world.textures.size());
                if (next.mesh.texture && world_) *next.mesh.texture += first_texture;
                if (auto& foliage = next.mesh.foliage) {
                    foliage->gray += first_texture;
                    foliage->gradient += first_texture;
                    if (foliage->opacity) *foliage->opacity += first_texture;
                }
                world.textures.insert(world.textures.end(), std::make_move_iterator(next.textures.begin()),
                                      std::make_move_iterator(next.textures.end()));
                ready.meshes.push_back(std::move(next.mesh));
                texture_bytes += bytes;
                ready_.pop_front();
            }
        }
        if (ready.ids.empty()) return;
        try {
            uint32_t first;
            if (world_) {
                world.meshes = std::move(ready.meshes);
                first = renderer.register_asset(world);
            } else {
                first = renderer.register_terrain(ready.meshes, ready.ids);
            }
            if (first != meshes.size()) throw std::logic_error("streamed mesh IDs are misaligned");
            for (size_t i = 0; i < ready.ids.size(); ++i) {
                const auto slot = ready.ids[i];
                const auto material = meshes[slot];
                meshes.push_back(material);
                resident_[slot] = first + static_cast<uint32_t>(i);
            }
            std::cout << "live " << label() << " registered sections=" << ready.ids.size() << std::endl;
        } catch (const std::length_error& error) {
            std::cerr << "live " << label() << " unavailable " << error.what() << std::endl;
        }
    }

    void resolve(TypedSceneFrame& frame) {
        std::vector<uint32_t> new_ids;
        size_t write = 0, loaded = 0, foliage = 0;
        for (size_t read = 0; read < frame.instances.size(); ++read) {
            auto instance = frame.instances[read];
            if (instance.mesh < selected_.size() && selected_[instance.mesh]) {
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
                if (!frame.foliage_v.empty() && frame.foliage_v[read] != no_foliage) ++foliage;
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
            std::cout << "live " << label() << " placed frame=" << frame.id << " instances=" << loaded << std::endl;
        }
        if (foliage && !reported_foliage_) {
            reported_foliage_ = true;
            std::cout << "live world foliage placed frame=" << frame.id << " instances=" << foliage << std::endl;
        }
    }

private:
    struct Batch {
        std::vector<uint32_t> ids;
        std::vector<Mesh> meshes;
    };

    struct Decoded {
        uint32_t id;
        Mesh mesh;
        std::vector<Texture> textures;
    };

    std::string_view label() const { return world_ ? "world models" : "terrain"; }

    static std::vector<bool> read_slots(const std::filesystem::path& manifest, size_t bootstrap_meshes) {
        std::ifstream input(manifest);
        std::string row;
        std::vector<bool> slots(bootstrap_meshes);
        size_t count = 0;
        while (std::getline(input, row)) {
            uint32_t slot{};
            std::istringstream record(row);
            if (!(record >> slot) || record.peek() != '\t' || slot >= slots.size() || slots[slot])
                throw std::invalid_argument("invalid streamed model manifest");
            slots[slot] = true;
            ++count;
        }
        if (!count) throw std::invalid_argument("missing streamed model manifest");
        return slots;
    }

    std::vector<Decoded> fetch(std::vector<uint32_t> ids, std::stop_token stop) const {
        namespace fs = std::filesystem;
        fs::create_directories(cache_);
        const auto job = cache_ / ((world_ ? L"world-job-" : L"terrain-job-") + std::to_wstring(GetCurrentProcessId()));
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
        if (world_) path(L"--world-untiler", untiler_);
        run_asset_decoder(python_, std::move(command), stop);
        std::ifstream response(result);
        std::vector<Decoded> ready;
        for (uint32_t id : ids) {
            uint32_t received{};
            std::string digest;
            if (!(response >> received >> digest) || received != id)
                throw std::runtime_error("mesh decoder returned the wrong slot");
            if (world_ && digest == "-") continue;
            if (!frame_stream::valid_digest(digest)) throw std::runtime_error("mesh decoder returned an invalid key");
            auto snapshot = load_snapshot(cache_ / ((world_ ? "world-" : "terrain-") + digest + ".nxs"));
            if (snapshot.meshes.size() != 1 || snapshot.textures.size() > (world_ ? 3 : 1))
                throw std::invalid_argument("invalid cached model geometry");
            Decoded decoded{id, std::move(snapshot.meshes.front()), {}};
            if (world_) decoded.textures = std::move(snapshot.textures);
            ready.push_back(std::move(decoded));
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
                ready_.insert(ready_.end(), std::make_move_iterator(ready.begin()), std::make_move_iterator(ready.end()));
            } catch (const std::exception& error) {
                std::cerr << "live " << label() << " unavailable " << error.what() << std::endl;
            }
        }
    }

    std::filesystem::path romfs_, cache_, python_, manifest_, untiler_;
    std::vector<bool> selected_;
    std::vector<uint32_t> resident_;
    std::vector<bool> requested_;
    bool world_, reported_{}, reported_foliage_{};
    std::mutex mutex_;
    std::condition_variable_any changed_;
    std::vector<uint32_t> pending_;
    std::deque<Decoded> ready_;
    std::jthread worker_;
};

}  // namespace native_scene
