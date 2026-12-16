#pragma once

#include "game_world.h"
#include "render.h"
#include "viewer_manifest_queue.h"
#include "viewer_playback.h"
#include "viewer_texture_digests.h"
#include "viewer_texture_staging.h"
#include "windows_channel.h"

#include <condition_variable>
#include <atomic>
#include <bit>
#include <charconv>
#include <deque>
#include <sstream>
#include <fstream>
#include <iostream>
#include <map>
#include <mutex>
#include <set>
#include <syncstream>
#include <thread>
#include <type_traits>
#include <variant>

namespace native_scene {

class LiveTerrain {
public:
    LiveTerrain(GameArchiveCache& archive_cache, const std::filesystem::path& manifest, size_t bootstrap_meshes,
                HANDLE view_ready, bool world = false, bool park_surfaces = false,
                bool directional_shadows = false, bool block_albedo = false)
        : archive_cache_(archive_cache), selected_(read_sources(manifest, bootstrap_meshes, world)), resident_(selected_.size()),
          requested_(resident_.size()), bounds_started_(resident_.size()), world_(world), park_surfaces_(park_surfaces),
          directional_shadows_(directional_shadows),
          block_albedo_(block_albedo), view_ready_(view_ready), worker_([this](std::stop_token stop) { decode(stop); }) {}

    void set_loading(bool loading) {
        std::lock_guard lock(mutex_);
        if (!loading && !loading_) return;
        loading_ = loading;
        if (loading) {
            // A newer loading source may retire demand before the previous view has revealed.
            work_.update({}, {});
            pending_bounds_.clear();
            has_view_demand_ = false;
        }
        changed_.notify_one();
    }

    bool poll(OffscreenRenderer& renderer, std::vector<MeshUse>& meshes, LiveUploadScope scope,
              LiveTextureStaging& staging, size_t max_background_bytes = SIZE_MAX) {
        Batch ready;
        Scene world;
        std::vector<StreamedTextureDigest> texture_digests;
        const bool required = scope == LiveUploadScope::required;
        bool settled_failure = false;
        {
            std::lock_guard lock(mutex_);
            settled_failure = !failed_.empty();
            for (const auto id : failed_) resident_[id].finished = true;
            failed_.clear();
            if (required != loading_) return false;
        }
        if (world_ && scope == LiveUploadScope::visible && poll_staged_world(renderer, meshes, staging, max_background_bytes, true))
            return true;

        WorldStageSlot* included_stage = nullptr;
        size_t approaching_sections = 0;
        {
            std::lock_guard lock(mutex_);
            size_t texture_bytes = 0;
            size_t background_bytes = 0;
            if (required) included_stage = find_staged_world(true);
            if (included_stage) {
                auto& section = included_stage->asset->section;
                texture_bytes = section.upload_bytes - section.geometry_bytes;
                append_section(ready, world, texture_digests, section);
            }
            while (!ready_.empty()) {
                if (included_stage && (included_stage->asset->geometry_ticket || included_stage->asset->shadow_ticket)) break;
                const auto fits_budget = [&](const auto& candidate) {
                    const bool compatible = world_ || ready.meshes.empty() || candidate.textures.empty() == world.textures.empty();
                    return compatible && (required || candidate.upload_bytes <= max_background_bytes - background_bytes);
                };
                auto item = std::ranges::find_if(ready_, [&](const auto& candidate) {
                    return work_.required(candidate.id) && fits_budget(candidate);
                });
                if (scope == LiveUploadScope::background && item == ready_.end()) {
                    item = std::ranges::find_if(ready_, [&](const auto& candidate) {
                        return work_.approaching(candidate.id) && fits_budget(candidate);
                    });
                    if (item == ready_.end()) item = std::ranges::find_if(ready_, fits_budget);
                }
                if (item == ready_.end()) break;
                auto& next = *item;
                filter_unsupported_park(renderer, next);
                filter_unsupported_terrain_maps(renderer, next);
                if (!fits_budget(next)) break;
                const auto bytes = next.upload_bytes - next.geometry_bytes;
                if (!ready.ids.empty() && texture_bytes + bytes > (16ull << 20)) break;
                approaching_sections += !work_.required(next.id) && work_.approaching(next.id);
                append_section(ready, world, texture_digests, next);
                texture_bytes += bytes;
                if (!required) background_bytes += next.upload_bytes;
                ready_.erase(item);
            }
        }
        if (included_stage) {
            register_staged_batch(*included_stage, renderer, meshes, staging, ready, world, texture_digests);
            return true;
        }
        if (!ready.ids.empty()) {
            register_batch(renderer, meshes, ready, world, texture_digests);
            if (approaching_sections)
                std::cout << "live " << label() << " approach upload sections=" << approaching_sections << '\n';
            return true;
        }
        if (required) return settled_failure;
        return world_ && scope == LiveUploadScope::background &&
            poll_staged_world(renderer, meshes, staging, max_background_bytes, false);
    }

    size_t prepare_view(const TypedSceneFrame& frame) {
        collect_upload_bounds();
        const LiveUploadView current(frame);
        std::set<uint32_t> waiting, inspect;
        std::vector<uint32_t> new_ids;
        for (const auto& instance : frame.instances) {
            const auto id = instance.mesh;
            if (id >= selected_.size() || !selected_[id] || resident_[id].finished || waiting.contains(id)) continue;
            const bool posed = world_ && !std::get<WorldMeshRecipe>(*selected_[id]).bindings.empty();
            if (loading_ && !resident_[id].bounds_known && !posed) {
                inspect.insert(id);
                continue;
            }
            if (!current.contains(instance, resident_[id].upload_bounds)) continue;
            waiting.insert(id);
            request(id, new_ids);
        }
        const auto required = waiting.size() + inspect.size();
        enqueue(new_ids, std::move(waiting), {}, inspect);
        return required;
    }

    void resolve(TypedSceneFrame& frame, const LiveUploadView* approaching = nullptr) {
        collect_upload_bounds();
        const LiveUploadView current(frame);
        std::vector<uint32_t> new_ids;
        std::set<uint32_t> visible_ids, soon;
        auto shadow_placements = shadow_companions_for(frame.instances);
        size_t write = 0, loaded = 0, foliage = 0;
        size_t emission_write = 0, particle_write = 0;
        InstanceMotionCursor<SurfaceEmissionMotion> emission_motion(frame.surface_emission_motion);
        InstanceMotionCursor<ParticleMaterialMotion> particle_motion(frame.particle_material_motion);
        for (size_t read = 0; read < frame.instances.size(); ++read) {
            auto instance = frame.instances[read];
            if (instance.mesh < selected_.size() && selected_[instance.mesh]) {
                const uint32_t original = instance.mesh;
                const auto& section = resident_[original];
                instance.mesh = section.mesh;
                if (instance.mesh == UINT32_MAX) {
                    if (!section.finished) {
                        request(original, new_ids);
                        const auto& placement = frame.instances[read];
                        if (visible_ids.contains(original)) continue;
                        if (current.contains(placement, section.upload_bounds)) visible_ids.insert(original);
                        else if (approaching && approaching->contains(placement, section.upload_bounds)) soon.insert(original);
                    }
                    continue;
                }
                if (section.shadow_alias != UINT32_MAX &&
                    shadow_placements.contains(shadow_placement(section.shadow_anchor, instance)))
                    instance.mesh = section.shadow_alias;
                // A tinted world model sends its live TEV color on every section; only tinted sections read it.
                if (world_ && !section.park_tint) std::ranges::fill(instance.rgba, 1.f);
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
        for (const auto& [placement, root] : shadow_placements) {
            const auto& section = resident_[placement.first];
            auto instance = root;
            for (uint32_t offset = 0; offset < section.shadow_count; ++offset) {
                instance.mesh = section.shadow_first + offset;
                frame.instances.push_back(instance);
            }
        }
        if (!shadow_placements.empty()) {
            if (!frame.palette_offsets.empty()) frame.palette_offsets.resize(frame.instances.size(), UINT32_MAX);
            if (!frame.foliage_v.empty()) frame.foliage_v.resize(frame.instances.size(), no_foliage);
            if (!reported_shadow_companions_) {
                reported_shadow_companions_ = true;
                std::cout << "live directional shadow companions placed frame=" << frame.id
                          << " roots=" << shadow_placements.size() << " instances=" << frame.instances.size() - write
                          << std::endl;
            }
        }
        enqueue(new_ids, std::move(visible_ids), std::move(soon));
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
    void collect_upload_bounds() {
        std::lock_guard lock(mutex_);
        for (const auto& [id, bounds] : upload_bounds_updates_) {
            resident_[id].upload_bounds = bounds;
            resident_[id].bounds_known = true;
        }
        upload_bounds_updates_.clear();
    }

    void request(uint32_t id, std::vector<uint32_t>& new_ids) {
        if (requested_[id]) return;
        requested_[id] = true;
        new_ids.push_back(id);
    }

    void enqueue(const std::vector<uint32_t>& ids, std::set<uint32_t> visible_ids, std::set<uint32_t> approaching_ids,
                 const std::set<uint32_t>& inspect = {}) {
        const bool demand = !visible_ids.empty() || !approaching_ids.empty() || !inspect.empty();
        if (ids.empty() && !demand && !has_view_demand_) return;
        has_view_demand_ = demand;
        std::lock_guard lock(mutex_);
        // The latest target view replaces queued inspections. Active archive reads can finish.
        pending_bounds_.clear();
        for (const auto id : inspect)
            if (!bounds_started_[id]) pending_bounds_.push_back(id);
        work_.update(ids, std::move(visible_ids), std::move(approaching_ids));
        changed_.notify_one();
    }

    struct Batch {
        std::vector<uint32_t> ids;
        std::vector<Mesh> meshes;
        std::vector<bool> shadow_fallbacks, park_tints;
        std::vector<std::pair<uint32_t, Scene>> shadow_companions;
    };

    struct Decoded {
        uint32_t id;
        Mesh mesh;
        std::vector<Texture> textures;
        std::vector<StreamedTextureDigest> digests;
        Scene shadow_companions{};
        size_t geometry_bytes{};
        size_t upload_bytes{};
        bool staging_failed{};
    };

    struct StagedWorld {
        Decoded section;
        bool textures_ready{};
        uint64_t geometry_ticket{}, shadow_ticket{};
        bool geometry_ready{}, shadow_ready{};
    };
    struct WorldStageSlot {
        LiveTextureLane lane;
        std::optional<StagedWorld> asset;
    };

    static void filter_unsupported_park(OffscreenRenderer& renderer, Decoded& section) {
        const auto& park = section.mesh.park_surface;
        if (!park || (renderer.supports_streamed_block_texture(section.textures.at(park->albedo)) &&
                      renderer.supports_streamed_block_texture(section.textures.at(park->normal)) &&
                      renderer.supports_streamed_block_texture(section.textures.at(park->mix)))) return;
        for (const auto& texture : std::span(section.textures).subspan(park->albedo))
            section.upload_bytes -= texture_storage_bytes(texture);
        section.textures.resize(park->albedo);
        section.digests.resize(park->albedo);
        discard_park_surface(section.mesh);
    }

    void filter_unsupported_terrain_maps(OffscreenRenderer& renderer, Decoded& section) const {
        auto& mesh = section.mesh;
        if ((!mesh.waterfall && !mesh.riverbed) || std::ranges::all_of(section.textures, [&](const auto& texture) {
                return !texture_block_bytes(texture) || renderer.supports_streamed_block_texture(texture);
            })) return;
        if (!mesh.riverbed || !std::get<TerrainSource>(*selected_[section.id]).uv) mesh.texcoords.clear();
        mesh.waterfall.reset();
        mesh.riverbed.reset();
        mesh.texture.reset();
        mesh.alpha_blend = false;
        mesh.vertex_colors.clear();
        section.textures.clear();
        section.digests.clear();
        section.upload_bytes = section.geometry_bytes;
    }

    void append_section(Batch& batch, Scene& world, std::vector<StreamedTextureDigest>& digests, Decoded& section) const {
        batch.ids.push_back(section.id);
        const auto first_texture = static_cast<uint32_t>(world.textures.size());
        if (section.mesh.texture && (world_ || !section.textures.empty())) *section.mesh.texture += first_texture;
        if (auto& water = section.mesh.waterfall) {
            water->normal += first_texture;
            water->specular += first_texture;
        }
        if (auto& bed = section.mesh.riverbed) {
            bed->normal += first_texture;
            bed->mix += first_texture;
            bed->bed += first_texture;
            bed->gray += first_texture;
        }
        if (auto& park = section.mesh.park_surface) {
            park->albedo += first_texture;
            park->normal += first_texture;
            park->mix += first_texture;
        }
        if (auto& foliage = section.mesh.foliage) {
            foliage->gray += first_texture;
            foliage->gradient += first_texture;
            if (foliage->opacity) *foliage->opacity += first_texture;
        }
        world.textures.insert(world.textures.end(), std::make_move_iterator(section.textures.begin()),
                              std::make_move_iterator(section.textures.end()));
        digests.insert(digests.end(), section.digests.begin(), section.digests.end());
        batch.shadow_fallbacks.push_back(section.mesh.directional_shadow_fallback && !section.mesh.alpha_blend);
        batch.park_tints.push_back(section.mesh.park_surface && section.mesh.park_surface->tint.has_value());
        batch.meshes.push_back(std::move(section.mesh));
        if (!section.shadow_companions.meshes.empty())
            batch.shadow_companions.emplace_back(section.id, std::move(section.shadow_companions));
    }

    void register_batch(OffscreenRenderer& renderer, std::vector<MeshUse>& meshes, Batch& batch,
                        Scene& world, std::span<const StreamedTextureDigest> digests,
                        uint64_t geometry_ticket = 0, uint64_t shadow_ticket = 0) {
        try {
            uint32_t first;
            if (world_ || !world.textures.empty()) {
                world.meshes = std::move(batch.meshes);
                first = renderer.register_asset(world, digests, geometry_ticket);
            } else {
                first = renderer.register_terrain(batch.meshes, batch.ids);
            }
            if (first != meshes.size()) throw std::logic_error("streamed mesh IDs are misaligned");
            for (size_t i = 0; i < batch.ids.size(); ++i) {
                const auto slot = batch.ids[i];
                const auto material = meshes[slot];
                meshes.push_back(material);
                auto& section = resident_[slot];
                section.mesh = first + static_cast<uint32_t>(i);
                section.shadow_fallback = batch.shadow_fallbacks[i];
                section.park_tint = batch.park_tints[i];
            }
            for (const auto slot : batch.ids)
                register_shadow_alias(renderer, meshes, resident_[slot]);
            for (const auto& [anchor, companions] : batch.shadow_companions)
                register_shadow_companions(renderer, meshes, anchor, companions, shadow_ticket);
            std::cout << "live " << label() << " registered sections=" << batch.ids.size() << std::endl;
            const auto packed_albedos = std::ranges::count_if(world.meshes, [&](const auto& mesh) {
                if (!mesh.texture || mesh.park_surface) return false;
                const auto& texture = world.textures[*mesh.texture];
                return texture.bc1 && !texture.srgb && !texture.lower_mips.empty() && texture.anisotropic_4x;
            });
            if (packed_albedos) std::cout << "live world authored albedo mips sections=" << packed_albedos << '\n';
        } catch (const std::length_error& error) {
            std::cerr << "live " << label() << " unavailable " << error.what() << std::endl;
        }
        for (const auto id : batch.ids) resident_[id].finished = true;
    }

    void register_staged_batch(WorldStageSlot& slot, OffscreenRenderer& renderer, std::vector<MeshUse>& meshes,
                               LiveTextureStaging& staging, Batch& batch, Scene& world,
                               std::span<const StreamedTextureDigest> digests) {
        const auto geometry = slot.asset->geometry_ready ? slot.asset->geometry_ticket : 0;
        const auto shadows = slot.asset->shadow_ready ? slot.asset->shadow_ticket : 0;
        if (!geometry) renderer.discard_staged_asset_geometry(slot.asset->geometry_ticket);
        if (!shadows) renderer.discard_staged_asset_geometry(slot.asset->shadow_ticket);
        try {
            register_batch(renderer, meshes, batch, world, digests, geometry, shadows);
        } catch (...) {
            discard_stage_resources(slot, renderer, staging);
            throw;
        }
        discard_stage_resources(slot, renderer, staging);
        slot.asset.reset();
    }

    WorldStageSlot* find_staged_world(bool visible) {
        const auto found = std::ranges::find_if(world_stages_, [&](const WorldStageSlot& slot) {
            return slot.asset && work_.required(slot.asset->section.id) == visible;
        });
        return found != world_stages_.end() ? &*found : nullptr;
    }

    WorldStageSlot* select_staged_world(OffscreenRenderer& renderer, LiveTextureStaging& staging,
                                       size_t budget, bool visible) {
        std::lock_guard lock(mutex_);
        if (auto* existing = find_staged_world(visible)) return existing;
        const auto free = std::ranges::find_if(world_stages_, [](const WorldStageSlot& candidate) { return !candidate.asset; });
        auto* slot = free != world_stages_.end() ? &*free : visible ? find_staged_world(false) : nullptr;
        if (!slot) return nullptr;
        const auto eligible = [&](auto& section) {
            if (work_.required(section.id) != visible || section.staging_failed || section.upload_bytes <= budget) return false;
            filter_unsupported_park(renderer, section);
            filter_unsupported_terrain_maps(renderer, section);
            return section.upload_bytes > budget;
        };
        auto candidate = std::ranges::find_if(ready_, [&](auto& section) {
            return work_.approaching(section.id) && eligible(section);
        });
        if (candidate == ready_.end()) candidate = std::ranges::find_if(ready_, eligible);
        if (candidate == ready_.end()) return nullptr;
        StagedWorld selected{std::move(*candidate)};
        if (slot->asset) {
            discard_stage_resources(*slot, renderer, staging);
            *candidate = std::move(slot->asset->section);
        } else {
            ready_.erase(candidate);
        }
        slot->asset.emplace(std::move(selected));
        return slot;
    }

    static void discard_stage_resources(WorldStageSlot& slot, OffscreenRenderer& renderer, LiveTextureStaging& staging) {
        renderer.discard_staged_asset_geometry(slot.asset->geometry_ticket);
        renderer.discard_staged_asset_geometry(slot.asset->shadow_ticket);
        staging.release(slot.lane);
    }

    void defer_failed_stage(WorldStageSlot& slot, OffscreenRenderer& renderer, LiveTextureStaging& staging,
                            const std::exception& error) {
        discard_stage_resources(slot, renderer, staging);
        std::lock_guard lock(mutex_);
        auto& section = slot.asset->section;
        std::cerr << "live world staging unavailable section=" << section.id << ' ' << error.what() << std::endl;
        // A speculative failure must leave the normal visibility promotion available.
        section.staging_failed = true;
        ready_.push_front(std::move(section));
        slot.asset.reset();
    }

    bool poll_staged_world(OffscreenRenderer& renderer, std::vector<MeshUse>& meshes,
                           LiveTextureStaging& staging, size_t budget, bool visible) {
        if (!budget) return false;
        auto* slot = select_staged_world(renderer, staging, budget, visible);
        if (!slot) return false;
        auto& [section, textures_ready, geometry_ticket, shadow_ticket, geometry_ready, shadow_ready] = *slot->asset;
        const auto lane = slot->lane;
        if (!staging.owns(lane)) textures_ready = false;
        try {
            if (!textures_ready && !section.textures.empty()) {
                const auto slice = staging.advance(lane, section.textures, section.digests, budget);
                textures_ready = slice.ready;
                if (slice.submitted_bytes) {
                    std::cout << "live world staging section=" << section.id << " bytes=" << slice.submitted_bytes
                              << " budget=" << budget << std::endl;
                    return true;
                }
            }
            if (!section.textures.empty() && !textures_ready) return false;
            if (section.geometry_bytes > budget || geometry_ticket || shadow_ticket) {
                const auto advance = [&](std::span<const Mesh> source, uint64_t& ticket, bool& ready) {
                    if (ready) return false;
                    const auto slice = renderer.stage_asset_geometry(source, ticket, budget);
                    ticket = slice.ticket;
                    ready = slice.ready;
                    if (slice.copied_bytes)
                        std::cout << "live world geometry staging section=" << section.id << " bytes=" << slice.copied_bytes
                                  << " budget=" << budget << " ready=" << slice.ready << std::endl;
                    return slice.copied_bytes != 0;
                };
                if (advance(std::span<const Mesh>(&section.mesh, 1), geometry_ticket, geometry_ready)) return true;
                if (!geometry_ready) return false;
                if (advance(section.shadow_companions.meshes, shadow_ticket, shadow_ready)) return true;
                if (!shadow_ready) return false;
            }
        } catch (const std::length_error& error) {
            defer_failed_stage(*slot, renderer, staging, error);
            return false;
        } catch (const std::invalid_argument& error) {
            defer_failed_stage(*slot, renderer, staging, error);
            return false;
        } catch (...) {
            discard_stage_resources(*slot, renderer, staging);
            throw;
        }
        Batch batch;
        Scene world;
        std::vector<StreamedTextureDigest> digests;
        append_section(batch, world, digests, section);
        register_staged_batch(*slot, renderer, meshes, staging, batch, world, digests);
        return true;
    }

    struct TerrainSource {
        std::string archive, model, shape;
        bool uv{};
    };
    using Source = std::variant<TerrainSource, WorldMeshRecipe>;

    struct ResidentSection {
        uint32_t mesh{UINT32_MAX};
        uint32_t shadow_anchor{UINT32_MAX}, shadow_alias{UINT32_MAX};
        uint32_t shadow_first{}, shadow_count{};
        bool shadow_fallback{}, finished{}, bounds_known{};
        bool park_tint{};  // Reads the world model's instance color as its live TEV tint (field_material_tint.h).
        std::optional<rigid_bounds::Bounds> upload_bounds;
    };

    using ShadowPlacement = std::pair<uint32_t, std::array<uint32_t, 12>>;

    static ShadowPlacement shadow_placement(uint32_t anchor, const NativeSceneLiveInstance& instance) {
        return {anchor, std::bit_cast<std::array<uint32_t, 12>>(instance.model)};
    }

    std::map<ShadowPlacement, NativeSceneLiveInstance> shadow_companions_for(
        std::span<const NativeSceneLiveInstance> instances) const {
        std::map<ShadowPlacement, NativeSceneLiveInstance> placements;
        if (!has_shadow_companions_ || instances.size() >= NATIVE_SCENE_LIVE_MAX_INSTANCES) return placements;
        auto remaining = NATIVE_SCENE_LIVE_MAX_INSTANCES - instances.size();
        for (const auto& instance : instances) {
            if (instance.mesh >= resident_.size()) continue;
            const auto count = resident_[instance.mesh].shadow_count;
            if (!count || count > remaining) continue;
            if (placements.try_emplace(shadow_placement(instance.mesh, instance), instance).second)
                remaining -= count;
        }
        return placements;
    }

    void register_shadow_alias(OffscreenRenderer& renderer, std::vector<MeshUse>& meshes, ResidentSection& section) {
        if (!section.shadow_fallback || section.mesh == UINT32_MAX || section.shadow_anchor == UINT32_MAX ||
            section.shadow_alias != UINT32_MAX || !resident_[section.shadow_anchor].shadow_count) return;
        try {
            const auto alias = renderer.register_shadow_suppressed_view(section.mesh);
            if (alias != meshes.size()) throw std::logic_error("shadow alias mesh IDs are misaligned");
            const auto use = meshes[section.mesh];
            meshes.push_back(use);
            section.shadow_alias = alias;
        } catch (const std::length_error& error) {
            // Keep this model's existing casters if we cannot replace its entire fallback set.
            resident_[section.shadow_anchor].shadow_count = 0;
            std::cerr << "live directional shadow alias unavailable " << error.what() << std::endl;
        } catch (const std::invalid_argument& error) {
            resident_[section.shadow_anchor].shadow_count = 0;
            std::cerr << "live directional shadow alias unavailable " << error.what() << std::endl;
        }
    }

    void register_shadow_companions(OffscreenRenderer& renderer, std::vector<MeshUse>& meshes,
                                    uint32_t anchor, const Scene& companions, uint64_t geometry_ticket = 0) {
        if (!std::ranges::all_of(companions.meshes, [](const Mesh& mesh) {
                return mesh.directional_shadow_only && mesh.casts_directional_shadow && !mesh.joint_count &&
                       !mesh.foliage && !mesh.alpha_blend;
            })) return;
        const auto& recipe = std::get<WorldMeshRecipe>(*selected_[anchor]);
        auto& root = resident_[anchor];
        try {
            const auto uses = mesh_uses(companions.meshes);
            root.shadow_first = renderer.register_asset(companions, {}, geometry_ticket);
            if (root.shadow_first != meshes.size()) throw std::logic_error("shadow companion mesh IDs are misaligned");
            meshes.insert(meshes.end(), uses.begin(), uses.end());
            root.shadow_count = static_cast<uint32_t>(uses.size());
            for (size_t i = 0; i < selected_.size(); ++i) {
                if (!selected_[i]) continue;
                const auto& section = std::get<WorldMeshRecipe>(*selected_[i]);
                if (!section.foreground || !section.bindings.empty() || section.archive != recipe.archive ||
                    section.model != recipe.model) continue;
                resident_[i].shadow_anchor = anchor;
                register_shadow_alias(renderer, meshes, resident_[i]);
            }
            if (root.shadow_count) {
                has_shadow_companions_ = true;
                std::cout << "live directional shadow companions registered " << recipe.model
                          << " sections=" << root.shadow_count << std::endl;
            }
        } catch (const std::length_error& error) {
            std::cerr << "live directional shadow companions unavailable " << error.what() << std::endl;
        } catch (const std::invalid_argument& error) {
            std::cerr << "live directional shadow companions unavailable " << error.what() << std::endl;
        }
    }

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

    using BoundsUpdate = std::pair<uint32_t, std::optional<rigid_bounds::Bounds>>;

    template<class Result, class Read>
    std::vector<Result> read_archives(const std::vector<uint32_t>& ids, std::stop_token stop, Read read) const {
        std::map<std::string_view, std::vector<uint32_t>> archives;
        for (auto id : ids) {
            const auto name = std::visit([](const auto& source) -> std::string_view { return source.archive; }, *selected_[id]);
            archives[name].push_back(id);
        }
        using Group = decltype(archives)::value_type;
        std::vector<const Group*> groups;
        for (const auto& group : archives) groups.push_back(&group);
        std::vector<std::vector<Result>> results(groups.size());
        std::atomic<size_t> next{};
        const auto run = [&] {
            while (!stop.stop_requested()) {
                const auto index = next.fetch_add(1, std::memory_order_relaxed);
                if (index >= groups.size()) return;
                const auto& [archive, slots] = *groups[index];
                try {
                    GameWorldAssets world_assets(archive_cache_, park_surfaces_, block_albedo_);
                    std::optional<GameAssetArchive> terrain;
                    if (!world_) terrain.emplace(archive_cache_.open(archive));
                    for (const auto id : slots) {
                        if (stop.stop_requested()) return;
                        const auto& source = *selected_[id];
                        try {
                            results[index].push_back(read(id, source, world_assets, terrain));
                        } catch (const std::exception& error) {
                            const auto model = std::visit([](const auto& entry) -> std::string_view { return entry.model; }, source);
                            std::osyncstream(std::cerr) << "live " << label()
                                << (std::is_same_v<Result, BoundsUpdate> ? " bounds unavailable slot " : " unavailable slot ")
                                << id << ' ' << model << ' ' << error.what() << '\n';
                        }
                    }
                } catch (const std::exception& error) {
                    std::osyncstream(std::cerr) << "live " << label()
                        << (std::is_same_v<Result, BoundsUpdate> ? " bounds unavailable " : " unavailable ")
                        << archive << ' ' << error.what() << '\n';
                }
            }
        };
        {
            std::vector<std::jthread> workers;
            for (size_t i = 1; i < std::min<size_t>(3, groups.size()); ++i) workers.emplace_back(run);
            run();
        }
        std::vector<Result> ready;
        for (auto& group : results)
            ready.insert(ready.end(), std::make_move_iterator(group.begin()), std::make_move_iterator(group.end()));
        return ready;
    }

    std::vector<Decoded> fetch(const std::vector<uint32_t>& ids, std::stop_token stop) const {
        auto ready = read_archives<Decoded>(ids, stop, [&](uint32_t id, const Source& source,
                GameWorldAssets& world_assets, const std::optional<GameAssetArchive>& terrain) -> Decoded {
            if (!world_) {
                const auto& entry = std::get<TerrainSource>(source);
                if (entry.archive == "FldProcGrass") {
                    try {
                        if (auto grass = terrain->field_grass(entry.model, entry.shape))
                            return {id, std::move(*grass), {}, {}, {}};
                    } catch (const std::invalid_argument& error) {
                        std::osyncstream(std::cerr) << "live field grass wind unavailable " << error.what() << '\n';
                    }
                }
                const bool riverbed = entry.archive == "FldUnitRiver" && entry.shape.ends_with("__mRiver");
                if (riverbed || entry.archive == "FldUnitFall") {
                    try {
                        auto surface = riverbed ? world_assets.riverbed(*terrain, entry.model, entry.shape) :
                                                  world_assets.waterfall(*terrain, entry.model, entry.shape);
                        if (surface) {
                            auto digests = digest_streamed_textures(surface->textures);
                            return {id, std::move(surface->meshes.front()), std::move(surface->textures), std::move(digests)};
                        }
                    } catch (const std::invalid_argument& error) {
                        std::osyncstream(std::cerr) << "live " << (riverbed ? "riverbed" : "waterfall")
                                                   << " material unavailable " << error.what() << '\n';
                    }
                }
                return {id, terrain->mesh(entry.model, entry.shape, entry.uv), {}, {}, {}};
            }
            const auto& recipe = std::get<WorldMeshRecipe>(source);
            auto decoded = world_assets.decode(recipe);
            auto digests = digest_streamed_textures(decoded.textures);
            Scene shadow_companions{};
            if (directional_shadows_) {
                try {
                    shadow_companions = world_assets.decode_shadow_companions(recipe);
                } catch (const std::invalid_argument& error) {
                    std::osyncstream(std::cerr) << "live directional shadow companions unavailable "
                                               << recipe.model << ' ' << error.what() << '\n';
                }
            }
            return {id, std::move(decoded.meshes.front()), std::move(decoded.textures),
                    std::move(digests), std::move(shadow_companions)};
        });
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

    void inspect_bounds(const std::vector<uint32_t>& ids, std::stop_token stop) {
        std::vector<BoundsUpdate> updates;
        try {
            updates = read_archives<BoundsUpdate>(ids, stop, [&](uint32_t id, const Source& source,
                    GameWorldAssets& world_assets, const std::optional<GameAssetArchive>& terrain) -> BoundsUpdate {
                if (world_) return {id, world_assets.bounds(std::get<WorldMeshRecipe>(source))};
                const auto& entry = std::get<TerrainSource>(source);
                return {id, terrain->mesh_bounds(entry.model, entry.shape)};
            });
        } catch (const std::exception& error) {
            std::osyncstream(std::cerr) << "live " << label() << " bounds unavailable " << error.what() << '\n';
        }
        std::set<uint32_t> inspected;
        size_t bounded = 0;
        for (const auto& [id, bounds] : updates) {
            inspected.insert(id);
            bounded += bounds.has_value();
        }
        for (const auto id : ids)
            if (!inspected.contains(id)) updates.emplace_back(id, std::nullopt);
        std::osyncstream(std::cout) << "live " << label() << " first view bounds=" << bounded
                                  << " sources=" << ids.size() << '\n';
        std::lock_guard lock(mutex_);
        upload_bounds_updates_.insert(upload_bounds_updates_.end(), updates.begin(), updates.end());
        if (view_ready_ && loading_) SetEvent(view_ready_);
    }

    void decode(std::stop_token stop) {
        while (!stop.stop_requested()) {
            std::vector<uint32_t> ids;
            bool inspect = false;
            {
                std::unique_lock lock(mutex_);
                if (!changed_.wait(lock, stop, [&] { return work_.has_work(!loading_) || !pending_bounds_.empty(); })) return;
                inspect = !work_.has_work(!loading_);
                if (inspect) {
                    ids.swap(pending_bounds_);
                    for (const auto id : ids) bounds_started_[id] = true;
                } else {
                    ids = work_.take([&](uint32_t id) {
                        return std::visit([](const auto& source) -> std::string_view { return source.archive; }, *selected_[id]);
                    }, !loading_);
                }
            }
            if (inspect) {
                inspect_bounds(ids, stop);
                continue;
            }
            std::vector<Decoded> ready;
            try {
                ready = fetch(ids, stop);
            } catch (const std::exception& error) {
                std::cerr << "live " << label() << " unavailable " << error.what() << std::endl;
            }
            std::set<uint32_t> decoded;
            std::vector<BoundsUpdate> bounds_updates;
            for (auto& result : ready) {
                decoded.insert(result.id);
                result.geometry_bytes = live_mesh_upload_bytes(result.mesh) + live_scene_upload_bytes(result.shadow_companions);
                result.upload_bytes = result.geometry_bytes;
                for (const auto& texture : result.textures) result.upload_bytes += texture_storage_bytes(texture);
                bounds_updates.emplace_back(result.id, rigid_upload_bounds(std::span<const Mesh>(&result.mesh, 1)));
            }
            std::lock_guard lock(mutex_);
            for (const auto id : ids)
                if (!decoded.contains(id)) failed_.push_back(id);
            for (const auto& [id, bounds] : bounds_updates) bounds_started_[id] = true;
            std::erase_if(pending_bounds_, [&](uint32_t id) { return bounds_started_[id]; });
            upload_bounds_updates_.insert(upload_bounds_updates_.end(), bounds_updates.begin(), bounds_updates.end());
            ready_.insert(ready_.end(), std::make_move_iterator(ready.begin()), std::make_move_iterator(ready.end()));
            if (view_ready_ && loading_) SetEvent(view_ready_);
        }
    }

    GameArchiveCache& archive_cache_;
    std::vector<std::optional<Source>> selected_;
    std::vector<ResidentSection> resident_;
    std::vector<bool> requested_, bounds_started_;
    const bool world_, park_surfaces_, directional_shadows_, block_albedo_;
    const HANDLE view_ready_;
    bool reported_{}, reported_foliage_{}, has_shadow_companions_{}, reported_shadow_companions_{};
    bool has_view_demand_{}, loading_{true};
    std::mutex mutex_;
    std::condition_variable_any changed_;
    LiveManifestQueue work_;
    std::vector<uint32_t> failed_, pending_bounds_;
    std::vector<BoundsUpdate> upload_bounds_updates_;
    std::deque<Decoded> ready_;
    std::array<WorldStageSlot, 2> world_stages_{{{LiveTextureLane::world}, {LiveTextureLane::speculative_world}}};
    std::jthread worker_;
};

}  // namespace native_scene
