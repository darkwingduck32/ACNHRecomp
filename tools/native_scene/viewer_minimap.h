#pragma once

#include "game_minimap.h"
#include "island_layout_channel.h"
#include "render.h"
#include "shore_contact_receivers.h"
#include "shore_contact_reference.h"
#include "viewer_playback.h"
#include "viewer_texture_digests.h"
#include "viewer_texture_staging.h"
#include "windows_catalog.h"

#include <condition_variable>
#include <iostream>
#include <map>
#include <mutex>
#include <sstream>
#include <thread>
#include <utility>

namespace native_scene {

class LiveIslandLayout {
public:
    LiveIslandLayout(std::wstring_view channel, const std::filesystem::path& romfs,
                     bool minimap, bool shoreline)
        : mailbox_(channel, false), romfs_(romfs),
          minimap_(minimap), shoreline_(shoreline),
          map_worker_(minimap ? std::jthread([this](std::stop_token stop) { decode_maps(stop); }) : std::jthread{}),
          shore_worker_(shoreline ? std::jthread([this](std::stop_token stop) { decode_shores(stop); }) : std::jthread{}) {}

    void collect_layout(LiveTextureStaging& staging) {
        if (auto update = mailbox_.updated(requested_)) {
            if (staged_shore_ && staged_shore_->source.acres != update->layout.acres)
                discard_shoreline_stage(staging);
            std::lock_guard lock(mutex_);
            requested_ = update->revision;
            if (shoreline_) {
                requested_acres_ = update->layout.acres;
                if (ready_shore_ && ready_shore_->acres != requested_acres_) ready_shore_.reset();
                if (staged_shore_ || uploaded_shores_.contains(*requested_acres_) || decoding_shore_ == requested_acres_ ||
                    (ready_shore_ && ready_shore_->acres == requested_acres_))
                    pending_shore_.reset();
                else
                    pending_shore_ = requested_acres_;
            }
            if (minimap_) {
                ready_map_.reset();
                staged_map_.reset();
                prepared_map_.reset();
                pending_map_.emplace(std::move(*update));
            }
            changed_.notify_all();
        }
    }

    bool shoreline_transition_needed(const TypedSceneFrame& frame) const {
        const auto revision = shoreline_revision(frame);
        std::lock_guard lock(mutex_);
        return needs_shoreline(revision) && !uploaded_shores_.contains(*requested_acres_);
    }

    struct ShorelinePreparation {
        bool pending{}, attempted_upload{};
    };

    bool poll_shoreline_upload(LiveTextureStaging& staging, size_t budget) {
        if (!budget) return false;
        {
            std::lock_guard lock(mutex_);
            if (!needs_shoreline(requested_) || uploaded_shores_.contains(*requested_acres_)) return false;
            take_ready_shoreline();
        }
        if (!staged_shore_ || staged_shore_->textures_ready) return false;
        try {
            return stage_shoreline_textures(staging, budget).submitted_bytes != 0;
        } catch (const std::length_error& error) {
            fail_shoreline_stage(staging, requested_, error);
        } catch (const std::invalid_argument& error) {
            fail_shoreline_stage(staging, requested_, error);
        } catch (...) {
            discard_shoreline_stage(staging);
            throw;
        }
        return false;
    }

    ShorelinePreparation prepare_shoreline(OffscreenRenderer& renderer, std::vector<MeshUse>& meshes,
                                           LiveTextureStaging& staging, const TypedSceneFrame& frame,
                                           bool allow_upload) {
        const auto revision = shoreline_revision(frame);
        if (!shoreline_ || !revision) return {};
        // The frame channel can advance just after the loop sampled the mailbox.
        // Retry once. The mailbox only retains the latest revision.
        if (revision > requested_) collect_layout(staging);
        {
            std::lock_guard lock(mutex_);
            if (!needs_shoreline(revision)) return {};
            const auto cached = uploaded_shores_.find(*requested_acres_);
            if (cached != uploaded_shores_.end()) {
                activate_shoreline(cached, revision, true);
                return {};
            }
            if (!allow_upload) return {.pending = true};
            take_ready_shoreline();
        }
        if (!staged_shore_) return {.pending = true};
        try {
            if (!staged_shore_->textures_ready) {
                constexpr size_t slice_bytes = 2ull << 20;
                const auto slice = stage_shoreline_textures(staging, slice_bytes);
                if (!slice.ready || slice.submitted_bytes)
                    return {.pending = true, .attempted_upload = slice.submitted_bytes != 0};
            }
            upload_shoreline(renderer, meshes, staged_shore_->source, revision);
        } catch (const std::length_error& error) {
            fail_shoreline_stage(staging, revision, error);
        } catch (const std::invalid_argument& error) {
            fail_shoreline_stage(staging, revision, error);
        } catch (...) {
            discard_shoreline_stage(staging);
            throw;
        }
        discard_shoreline_stage(staging);
        return {.attempted_upload = true};
    }

    bool poll_minimap(OffscreenRenderer& renderer, size_t budget) {
        std::optional<uint32_t> slot;
        {
            std::lock_guard lock(mutex_);
            if (!staged_map_ && ready_map_ && ready_map_->revision == requested_)
                staged_map_ = std::exchange(ready_map_, std::nullopt);
            if (!staged_map_) return false;
            if (const auto match = uploaded_maps_.find(staged_map_->key); match != uploaded_maps_.end())
                slot = match->second;
        }

        auto& map = *staged_map_;
        bool attempted = false;
        if (!slot) {
            if (!map.texture) throw std::logic_error("missing new minimap texture");
            if (!budget || texture_storage_bytes(*map.texture) > budget) return false;
            slot = register_minimap_texture(renderer, *map.texture);
            if (!slot) {
                staged_map_.reset();
                return true;
            }
            {
                std::lock_guard lock(mutex_);
                uploaded_maps_.emplace(map.key, *slot);
            }
            map.texture.reset();
            attempted = true;
        }

        if (!icons_texture_ && !icons_unavailable_ && map.icons) {
            if (attempted || !budget || texture_storage_bytes(map.icons->texture) > budget) return attempted;
            const auto icons_slot = register_minimap_texture(renderer, map.icons->texture);
            {
                std::lock_guard lock(mutex_);
                icons_texture_ = icons_slot;
                icons_unavailable_ = !icons_slot;
            }
            if (icons_slot) {
                texture_limit_ = std::max(texture_limit_, size_t(*icons_slot) + 1);
                icons_ = std::move(map.icons->uv);
                opaque_full_map_background_ = map.icons->opaque_full_map_background;
                std::cout << "live minimap icons registered count=" << icons_.size() << std::endl;
            }
            attempted = true;
        }

        texture_limit_ = std::max(texture_limit_, size_t(*slot) + 1);
        prepared_map_ = PreparedMap{map.revision, *slot};
        staged_map_.reset();
        std::cout << "live minimap registered revision=" << prepared_map_->revision
                  << " texture=" << prepared_map_->texture << std::endl;
        return attempted;
    }

    bool resolve(TypedSceneFrame& frame) {
        if (prepared_map_ && std::ranges::any_of(frame.sprites, [&](const auto& sprite) {
                return sprite.texture == (asset_channel::dynamic_bit | prepared_map_->revision);
            })) {
            map_revision_ = prepared_map_->revision;
            texture_ = prepared_map_->texture;
            prepared_map_.reset();
            std::cout << "live minimap activated revision=" << map_revision_ << " frame=" << frame.id << '\n';
        }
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
        bool full_map_present = false;
        bool opaque_backdrop_present = false;
        for (auto& sprite : frame.sprites) {
            if (!(sprite.texture & asset_channel::dynamic_bit)) continue;
            if (icon(sprite)) {
                const auto index = sprite.texture & island_layout::revision_mask;
                const auto& uv = icons_[index];
                if (opaque_full_map_background_ && index == static_cast<uint32_t>(minimap::FullMapArt::background))
                    opaque_backdrop_present |= covers_viewport_with_opaque_texture(sprite);
                sprite.texture = *icons_texture_;
                for (unsigned i = 0; i < 4; ++i)
                    sprite.uv[i] = std::lerp(uv[i % 2], uv[i % 2 + 2], sprite.uv[i]);
                if (traced_icons_ != map_revision_) {
                    std::cout << "live minimap markers placed revision=" << map_revision_ << " frame=" << frame.id << std::endl;
                    traced_icons_ = map_revision_;
                }
                continue;
            }
            sprite.texture = texture_;
            // The publisher uses the original window UVs as selectors.
            constexpr std::array<float, 4> full_uv{0, 0, 1, 1};
            if (minimap::is_full_map_window(sprite.uv)) {
                const auto uv = minimap::island_atlas_full_uv();
                for (unsigned i = 0; i < 4; ++i)
                    sprite.uv[i] = std::lerp(uv[i % 2], uv[i % 2 + 2], sprite.uv[i] * 2.f);
                if (!full_map_open_)
                    std::cout << "live full island map placed revision=" << map_revision_ << " frame=" << frame.id << '\n';
                full_map_present = true;
            } else {
                if (std::ranges::equal(sprite.uv, full_uv))
                    std::ranges::copy(minimap::island_atlas_window_uv(0), sprite.uv);
                else for (uint32_t key = 1; key < minimap::window_profiles.size(); ++key) {
                    if (std::ranges::equal(sprite.uv, minimap::window_uv(key))) {
                        std::ranges::copy(minimap::island_atlas_window_uv(key), sprite.uv);
                        break;
                    }
                }
            }
            if (traced_map_ != map_revision_) {
                std::cout << "live minimap placed revision=" << map_revision_ << " frame=" << frame.id << std::endl;
                traced_map_ = map_revision_;
            }
        }
        full_map_open_ = full_map_present;
        resolve_shoreline(frame);
        return full_map_present && opaque_backdrop_present;
    }

    std::size_t texture_limit() const noexcept { return texture_limit_; }

private:
    bool full_map_open_{};
    struct MapResult {
        uint32_t revision;
        std::string key;
        std::optional<Texture> texture;
        std::optional<MinimapMarkers> icons;
    };
    struct PreparedMap {
        uint32_t revision, texture;
    };
    struct ShoreResult {
        ShorelineAcres acres;
        Scene scene;
        std::vector<StreamedTextureDigest> texture_digests;
        ShoreContactReceivers contacts;
    };
    struct ShoreStage {
        ShoreResult source;
        bool textures_ready{};
    };
    struct UploadedShore {
        std::vector<NativeSceneLiveInstance> instances;
        ShoreContactReceivers contacts;
    };
    using UploadedShores = std::map<ShorelineAcres, UploadedShore>;

    static std::optional<uint32_t> register_minimap_texture(OffscreenRenderer& renderer, const Texture& texture) {
        try {
            return renderer.register_texture(texture);
        } catch (const std::length_error& error) {
            std::cerr << "live island asset unavailable " << error.what() << std::endl;
            return std::nullopt;
        }
    }

    static bool shoreline_tagged(const NativeSceneLiveInstance& instance) {
        return (instance.mesh & island_layout::shoreline_tag) == island_layout::shoreline_tag;
    }

    static uint32_t shoreline_revision(const TypedSceneFrame& frame) {
        const auto marker = std::ranges::find_if(frame.instances, shoreline_tagged);
        return marker == frame.instances.end() ? 0 : marker->mesh & island_layout::revision_mask;
    }

    bool needs_shoreline(uint32_t revision) const {
        return shoreline_ && revision && revision == requested_ && requested_acres_ &&
            revision != shore_revision_ && revision != failed_shore_revision_;
    }

    // Called on the render thread with the worker mailbox locked.
    void take_ready_shoreline() {
        if (staged_shore_ || !ready_shore_ || ready_shore_->acres != requested_acres_) return;
        staged_shore_.emplace(ShoreStage{std::move(*ready_shore_)});
        ready_shore_.reset();
    }

    StreamedTextureStage stage_shoreline_textures(LiveTextureStaging& staging, size_t budget) {
        auto& stage = *staged_shore_;
        const auto slice = staging.advance(LiveTextureLane::shoreline, stage.source.scene.textures,
                                           stage.source.texture_digests, budget);
        stage.textures_ready = slice.ready;
        if (slice.submitted_bytes)
            std::cout << "live shoreline staging revision=" << requested_ << " bytes=" << slice.submitted_bytes
                      << " budget=" << budget << " ready=" << slice.ready << std::endl;
        if (slice.ready)
            std::cout << "live shoreline staged revision=" << requested_ << std::endl;
        return slice;
    }

    void discard_shoreline_stage(LiveTextureStaging& staging) {
        if (!staged_shore_) return;
        staging.release(LiveTextureLane::shoreline);
        staged_shore_.reset();
    }

    void fail_shoreline_stage(LiveTextureStaging& staging, uint32_t revision, const std::exception& error) {
        discard_shoreline_stage(staging);
        {
            std::lock_guard lock(mutex_);
            failed_shore_revision_ = revision;
        }
        std::cerr << "live shoreline unavailable revision=" << revision << ' ' << error.what() << std::endl;
    }

    void upload_shoreline(OffscreenRenderer& renderer, std::vector<MeshUse>& meshes, ShoreResult& ready,
                          uint32_t revision) {
        if (ready.scene.instances.size() > NATIVE_SCENE_LIVE_MAX_INSTANCES)
            throw std::length_error("shoreline exceeds the scene instance limit");
        std::vector<NativeSceneLiveInstance> instances;
        if (!ready.scene.meshes.empty()) {
            instances.reserve(ready.scene.instances.size());
            const auto before = renderer.streamed_asset_usage();
            const auto first = renderer.register_asset(ready.scene, ready.texture_digests);
            if (first != meshes.size()) throw std::logic_error("live shoreline mesh IDs are misaligned");
            const auto uses = mesh_uses(ready.scene.meshes);
            meshes.insert(meshes.end(), uses.begin(), uses.end());
            for (const auto& instance : ready.scene.instances) {
                NativeSceneLiveInstance result{first + instance.mesh, {}, {}};
                std::ranges::copy(instance.rgba, result.rgba);
                std::ranges::copy(instance.model, result.model);
                instances.push_back(result);
            }
            const auto after = renderer.streamed_asset_usage();
            std::cout << "live shoreline upload revision=" << revision
                      << " new_bytes=" << after.bytes - before.bytes
                      << " reused_textures=" << after.reused_textures - before.reused_textures << '\n';
        }
        auto shoreline = UploadedShore{std::move(instances), std::move(ready.contacts)};
        activate_shoreline(uploaded_shores_.emplace(ready.acres, std::move(shoreline)).first, revision, false);
    }

    void activate_shoreline(UploadedShores::const_iterator shore, uint32_t revision, bool reused) {
        shore_ = &shore->second;
        shore_revision_ = revision;
        std::cout << "live shoreline " << (reused ? "reused" : "registered") << " revision=" << shore_revision_
                  << " instances=" << shore_->instances.size() << std::endl;
    }

    void resolve_shoreline(TypedSceneFrame& frame) {
        const size_t count = std::ranges::count_if(frame.instances, shoreline_tagged);
        if (!count) return;
        if (count != 1) throw std::invalid_argument("multiple shoreline revisions in one scene");
        const auto marker = std::ranges::find_if(frame.instances, shoreline_tagged);
        const auto index = marker - frame.instances.begin();
        const auto revision = marker->mesh & island_layout::revision_mask;
        frame.instances.erase(marker);
        if (!frame.palette_offsets.empty()) frame.palette_offsets.erase(frame.palette_offsets.begin() + index);
        if (!frame.foliage_v.empty()) frame.foliage_v.erase(frame.foliage_v.begin() + index);
        const size_t replacements = shore_ && revision == shore_revision_ &&
                                    shore_->instances.size() <= NATIVE_SCENE_LIVE_MAX_INSTANCES - frame.instances.size()
                                        ? shore_->instances.size() : 0;
        replace_instance_motion(frame.surface_emission_motion, index, replacements);
        replace_instance_motion(frame.particle_material_motion, index, replacements);
        if (!replacements) return;
        const auto& shore_instances = shore_->instances;
        frame.instances.insert(frame.instances.begin() + index, shore_instances.begin(), shore_instances.end());
        if (!frame.palette_offsets.empty())
            frame.palette_offsets.insert(frame.palette_offsets.begin() + index, replacements, UINT32_MAX);
        if (!frame.foliage_v.empty())
            frame.foliage_v.insert(frame.foliage_v.begin() + index, replacements, no_foliage);
        size_t land_contacts{}, ocean_contacts{};
        for (auto& instance : frame.instances) {
            if (!shore_contact::pending(instance.mesh)) continue;
            const bool water_only = instance.mesh & shore_contact::water_bit;
            const auto surface = shore_->contacts.at(instance.model[2], instance.model[10], water_only);
            if (!surface) continue;
            // A small lift keeps the contact plane separate from the ocean's depth surface.
            shore_contact::apply(instance, surface->height + (surface->water ? .01f : 0.f));
            ++(surface->water ? ocean_contacts : land_contacts);
        }
        if (ocean_contacts || land_contacts)
            std::cout << "live shoreline contacts source=" << frame.id << " land=" << land_contacts
                      << " ocean=" << ocean_contacts << '\n';
        if (traced_shore_ != shore_revision_) {
            std::cout << "live shoreline placed revision=" << shore_revision_ << " frame=" << frame.id << std::endl;
            traced_shore_ = shore_revision_;
        }
    }

    static std::string map_key(island_layout::Layout& layout) {
        catalog_digest::Sha256 digest;
        const auto append = [&](auto& values) {
            digest.update({reinterpret_cast<UCHAR*>(values.data()), sizeof(values)});
        };
        append(layout.tiles);
        append(layout.acres);
        append(layout.infrastructure);
        return catalog_digest::digest_hex(digest.finish());
    }

    void decode_maps(std::stop_token stop) {
        std::optional<GameMinimap> resources;
        while (!stop.stop_requested()) {
            std::optional<island_layout::Update> next;
            {
                std::unique_lock lock(mutex_);
                if (!changed_.wait(lock, stop, [&] { return pending_map_.has_value(); })) return;
                next = std::exchange(pending_map_, std::nullopt);
            }
            try {
                auto& layout = next->layout;
                MapResult asset{next->revision, map_key(layout)};
                bool has_map, has_icons;
                {
                    std::lock_guard lock(mutex_);
                    has_map = uploaded_maps_.contains(asset.key);
                    has_icons = icons_texture_.has_value() || icons_unavailable_;
                }
                if (!resources) resources.emplace(romfs_);
                if (!has_map) {
                    asset.texture = resources->compose_atlas(layout.tiles, layout.acres, layout.infrastructure, stop);
                    if (stop.stop_requested()) return;
                    std::ostringstream trace;
                    trace << "live minimap decoded " << asset.key << " in C++\n";
                    if (std::ranges::any_of(layout.infrastructure, [](const auto& item) {
                            return item.structure != minimap::Structure::empty;
                        })) {
                        trace << "live minimap infrastructure composed";
                        for (const auto& item : layout.infrastructure)
                            if (item.structure != minimap::Structure::empty)
                                trace << ' ' << static_cast<uint32_t>(item.structure);
                        trace << " in C++\n";
                    }
                    std::cout << trace.str() << std::flush;
                }
                if (!has_icons) {
                    try {
                        asset.icons = resources->markers();
                        std::cout << "live minimap icons decoded in C++\n" << std::flush;
                    } catch (const std::exception& error) {
                        std::cerr << "live minimap markers unavailable " << error.what() << std::endl;
                    }
                }
                std::lock_guard lock(mutex_);
                if (next->revision == requested_) ready_map_.emplace(std::move(asset));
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
                auto digests = digest_streamed_textures(scene.textures);
                auto contacts = ShoreContactReceivers(scene, stop);
                if (stop.stop_requested()) return;
                result.emplace(ShoreResult{next, std::move(scene), std::move(digests), std::move(contacts)});
            } catch (const std::exception& error) {
                if (!stop.stop_requested()) std::cerr << "live shoreline unavailable " << error.what() << std::endl;
            }
            std::lock_guard lock(mutex_);
            decoding_shore_.reset();
            if (requested_acres_ == next) {
                if (result) ready_shore_ = std::move(result);
                else failed_shore_revision_ = requested_;
            }
        }
    }

    island_layout::Mailbox mailbox_;
    std::filesystem::path romfs_;
    bool minimap_, shoreline_;
    mutable std::mutex mutex_;
    std::condition_variable_any changed_;
    std::optional<island_layout::Update> pending_map_;
    std::optional<MapResult> ready_map_;
    std::optional<MapResult> staged_map_;
    std::optional<PreparedMap> prepared_map_;
    std::optional<ShorelineAcres> pending_shore_, decoding_shore_;
    std::optional<ShoreResult> ready_shore_;
    std::optional<ShoreStage> staged_shore_;
    std::map<std::string, uint32_t> uploaded_maps_;
    std::optional<uint32_t> icons_texture_;
    bool icons_unavailable_{};
    bool opaque_full_map_background_{};
    std::vector<std::array<float, 4>> icons_;
    UploadedShores uploaded_shores_;
    std::optional<ShorelineAcres> requested_acres_;
    const UploadedShore* shore_{};
    uint32_t requested_{}, texture_{}, map_revision_{}, traced_map_{}, traced_icons_{}, shore_revision_{}, traced_shore_{};
    uint32_t failed_shore_revision_{};
    size_t texture_limit_{};
    std::jthread map_worker_, shore_worker_;
};

}  // namespace native_scene
