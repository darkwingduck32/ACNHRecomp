#pragma once

#include "game_world.h"
#include "render.h"
#include "viewer_playback.h"
#include "viewer_texture_digests.h"

#include <condition_variable>
#include <atomic>
#include <charconv>
#include <deque>
#include <sstream>
#include <fstream>
#include <iostream>
#include <map>
#include <mutex>
#include <numeric>
#include <set>
#include <syncstream>
#include <thread>
#include <variant>

namespace native_scene {

class LiveTerrain {
public:
    LiveTerrain(const std::filesystem::path& romfs, const std::filesystem::path& manifest, size_t bootstrap_meshes,
                bool world = false, bool park_surfaces = false)
        : romfs_(romfs), selected_(read_sources(manifest, bootstrap_meshes, world)), resident_(selected_.size(), UINT32_MAX),
          requested_(resident_.size()), world_(world), park_surfaces_(park_surfaces),
          worker_([this](std::stop_token stop) { decode(stop); }) {}

    void poll(OffscreenRenderer& renderer, std::vector<MeshUse>& meshes) {
        Batch ready;
        Scene world;
        std::vector<StreamedTextureDigest> texture_digests;
        {
            std::lock_guard lock(mutex_);
            size_t texture_bytes = 0;
            while (!ready_.empty()) {
                auto& next = ready_.front();
                if (const auto& park = next.mesh.park_surface; park &&
                    (!renderer.supports_streamed_block_texture(next.textures.at(park->albedo)) ||
                     !renderer.supports_streamed_block_texture(next.textures.at(park->normal)) ||
                     !renderer.supports_streamed_block_texture(next.textures.at(park->mix)))) {
                    next.textures.resize(park->albedo);
                    next.digests.resize(park->albedo);
                    discard_park_surface(next.mesh);
                }
                const auto bytes = std::accumulate(next.textures.begin(), next.textures.end(), size_t{0},
                    [](size_t total, const Texture& texture) { return total + texture_storage_bytes(texture); });
                if (!ready.ids.empty() && texture_bytes + bytes > (16ull << 20)) break;
                ready.ids.push_back(next.id);
                const auto first_texture = static_cast<uint32_t>(world.textures.size());
                if (next.mesh.texture && world_) *next.mesh.texture += first_texture;
                if (auto& park = next.mesh.park_surface) {
                    park->albedo += first_texture;
                    park->normal += first_texture;
                    park->mix += first_texture;
                }
                if (auto& foliage = next.mesh.foliage) {
                    foliage->gray += first_texture;
                    foliage->gradient += first_texture;
                    if (foliage->opacity) *foliage->opacity += first_texture;
                }
                world.textures.insert(world.textures.end(), std::make_move_iterator(next.textures.begin()),
                                      std::make_move_iterator(next.textures.end()));
                texture_digests.insert(texture_digests.end(), next.digests.begin(), next.digests.end());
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
                first = renderer.register_asset(world, texture_digests);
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
        size_t emission_write = 0, particle_write = 0;
        InstanceMotionCursor<SurfaceEmissionMotion> emission_motion(frame.surface_emission_motion);
        InstanceMotionCursor<ParticleMaterialMotion> particle_motion(frame.particle_material_motion);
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
            const auto index = static_cast<uint32_t>(write);
            emission_write += emission_motion.compact(std::span(frame.surface_emission_motion).subspan(emission_write), read, index);
            particle_write += particle_motion.compact(std::span(frame.particle_material_motion).subspan(particle_write), read, index);
            ++write;
        }
        frame.surface_emission_motion.resize(emission_write);
        frame.particle_material_motion.resize(particle_write);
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
        std::vector<StreamedTextureDigest> digests;
    };

    struct TerrainSource {
        std::string archive, model, shape;
        bool uv{};
    };
    using Source = std::variant<TerrainSource, WorldMeshRecipe>;

    std::string_view label() const { return world_ ? "world models" : "terrain"; }

    static std::vector<std::optional<Source>> read_sources(const std::filesystem::path& manifest,
                                                         size_t bootstrap_meshes, bool world) {
        std::ifstream input(manifest);
        std::string row;
        std::vector<std::optional<Source>> slots(bootstrap_meshes);
        size_t count = 0;
        while (std::getline(input, row)) {
            const auto tab = row.find('\t');
            uint32_t slot{};
            if (tab == std::string::npos) throw std::invalid_argument("invalid streamed model manifest");
            const auto result = std::from_chars(row.data(), row.data() + tab, slot);
            if (result.ec != std::errc{} || result.ptr != row.data() + tab || slot >= slots.size() || slots[slot])
                throw std::invalid_argument("invalid streamed model manifest");
            if (world) {
                slots[slot] = read_world_recipe(std::string_view(row).substr(tab + 1));
            } else {
                TerrainSource source;
                std::istringstream record(row.substr(tab + 1));
                char uv;
                std::string extra;
                if (!(record >> source.archive >> source.model >> source.shape >> uv) ||
                    (uv != '0' && uv != '1') || (record >> extra))
                    throw std::invalid_argument("invalid streamed terrain source");
                source.uv = uv == '1';
                slots[slot] = std::move(source);
            }
            ++count;
        }
        if (!count) throw std::invalid_argument("missing streamed model manifest");
        return slots;
    }

    std::vector<Decoded> fetch(const std::vector<uint32_t>& ids, std::stop_token stop) const {
        std::map<std::string_view, std::vector<uint32_t>> archives;
        for (auto id : ids) {
            const auto name = std::visit([](const auto& source) -> std::string_view { return source.archive; }, *selected_[id]);
            archives[name].push_back(id);
        }
        using Group = decltype(archives)::value_type;
        std::vector<const Group*> groups;
        for (const auto& group : archives) groups.push_back(&group);
        std::vector<std::vector<Decoded>> results(groups.size());
        std::atomic<size_t> next{};
        const auto run = [&] {
            while (!stop.stop_requested()) {
                const auto index = next.fetch_add(1, std::memory_order_relaxed);
                if (index >= groups.size()) return;
                const auto& [archive, slots] = *groups[index];
                try {
                    GameWorldAssets world_assets(romfs_, park_surfaces_);
                    std::optional<GameAssetArchive> terrain;
                    if (!world_) terrain.emplace(romfs_, archive);
                    for (const auto id : slots) {
                        if (stop.stop_requested()) return;
                        const auto& source = *selected_[id];
                        try {
                            if (world_) {
                                auto decoded = world_assets.decode(std::get<WorldMeshRecipe>(source));
                                auto digests = digest_streamed_textures(decoded.textures);
                                results[index].push_back({id, std::move(decoded.meshes.front()), std::move(decoded.textures),
                                                         std::move(digests)});
                            } else {
                                const auto& entry = std::get<TerrainSource>(source);
                                results[index].push_back({id, terrain->mesh(entry.model, entry.shape, entry.uv), {}});
                            }
                        } catch (const std::exception& error) {
                            const auto model = std::visit([](const auto& entry) -> std::string_view { return entry.model; }, source);
                            std::osyncstream(std::cerr) << "live " << (world_ ? "world model" : "terrain")
                                                       << " unavailable slot " << id << ' ' << model << ' ' << error.what() << '\n';
                        }
                    }
                } catch (const std::exception& error) {
                    std::osyncstream(std::cerr) << "live " << label() << " unavailable " << archive << ' ' << error.what() << '\n';
                }
            }
        };
        {
            std::vector<std::jthread> workers;
            for (size_t i = 1; i < std::min<size_t>(3, groups.size()); ++i) workers.emplace_back(run);
            run();
        }
        std::vector<Decoded> ready;
        for (auto& group : results)
            ready.insert(ready.end(), std::make_move_iterator(group.begin()), std::make_move_iterator(group.end()));
        std::osyncstream(std::cout) << "live " << label() << " decoded " << ready.size() << " requested sections in C++\n";
        if (world_) {
            std::set<std::string_view> foreground;
            for (const auto& section : ready) {
                const auto& source = std::get<WorldMeshRecipe>(*selected_[section.id]);
                if (source.foreground) foreground.insert(source.model);
            }
            if (!foreground.empty()) {
                std::osyncstream trace(std::cout);
                trace << "live foreground models";
                for (const auto model : foreground) trace << ' ' << model;
                trace << '\n';
            }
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
                auto ready = fetch(ids, stop);
                std::lock_guard lock(mutex_);
                ready_.insert(ready_.end(), std::make_move_iterator(ready.begin()), std::make_move_iterator(ready.end()));
            } catch (const std::exception& error) {
                std::cerr << "live " << label() << " unavailable " << error.what() << std::endl;
            }
        }
    }

    std::filesystem::path romfs_;
    std::vector<std::optional<Source>> selected_;
    std::vector<uint32_t> resident_;
    std::vector<bool> requested_;
    const bool world_, park_surfaces_;
    bool reported_{}, reported_foliage_{};
    std::mutex mutex_;
    std::condition_variable_any changed_;
    std::vector<uint32_t> pending_;
    std::deque<Decoded> ready_;
    std::jthread worker_;
};

}  // namespace native_scene
