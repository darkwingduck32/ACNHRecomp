#pragma once

#include "design_channel.h"
#include "game_asset.h"
#include "furnishing_texture_motion.h"
#include "field_material_tint.h"
#include "furnishing_visibility.h"
#include "game_world.h"
#include "live_assets_channel.h"
#include "render.h"
#include "shore_contact_reference.h"
#include "viewer_playback.h"
#include "viewer_texture_digests.h"
#include "viewer_texture_staging.h"
#include "viewer_fishing_line.h"

#include <charconv>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <iostream>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <syncstream>
#include <thread>
#include <tuple>

namespace native_scene {

class LiveFurniture {
public:
    LiveFurniture(std::wstring_view channel, std::filesystem::path romfs, GameArchiveCache& archives, bool park_surfaces = false,
                  bool actor_block_albedo = false, bool field_block_albedo = false, HANDLE view_ready = nullptr)
        : registry_(channel, false), room_archives_(channel, false, asset_channel::RegistryUse::room_archives),
          channel_(channel), romfs_(std::move(romfs)), archives_(archives), park_surfaces_(park_surfaces),
          actor_block_albedo_(actor_block_albedo), field_block_albedo_(field_block_albedo),
          view_ready_(view_ready),
          worker_([this](std::stop_token stop) { decode(stop, DecodeLane::main); }),
          room_worker_([this](std::stop_token stop) { decode(stop, DecodeLane::room); }) {}

    bool uses_greenhouse_preview() const { return greenhouse_grass_preview_; }

    void collect_view_requests() { collect_requests(); }

    void preload_loading_archives(uint64_t loading_source) {
        const auto count = room_archives_.size();
        if (count == next_room_archive_) return;
        // Files can open just before the source reports a sustained scene gap.
        const auto earliest = first_room_archive_cue(loading_source);
        constexpr uint32_t max_recent_cues = 48;
        constexpr size_t max_preloads = 12;
        std::vector<RoomArchiveCue> recent;
        for (auto index = count; index > next_room_archive_ && recent.size() < max_recent_cues;) {
            const auto cue = room_archives_.at(--index);
            const auto name = asset_channel::Asset::name(cue.archive);
            const auto priority = asset_channel::loading_archive_priority(name);
            if (priority != asset_channel::ArchiveLoadPriority::menu && cue.item_id >= earliest)
                recent.push_back({std::string(name), cue.item_id, priority});
        }
        next_room_archive_ = count;
        if (recent.empty()) return;
        std::ranges::reverse(recent);
        std::lock_guard lock(mutex_);
        for (auto& cue : recent) {
            if (std::ranges::find(room_preloads_, cue.name, &RoomArchiveCue::name) != room_preloads_.end()) continue;
            const auto priority = cue.priority;
            if (room_preloads_.size() == max_preloads) {
                if (priority <= room_preloads_.back().priority) continue;
                room_preloads_.pop_back();
            }
            const auto position = std::ranges::find_if(room_preloads_, [priority](const auto& pending) {
                return pending.priority < priority;
            });
            room_preloads_.insert(position, std::move(cue));
        }
        changed_.notify_all();
    }

    // Loading progress may precede the first typed frame of the target scene.
    void wait_for_view_requests(uint64_t loading_source = 0) {
        {
            std::lock_guard lock(mutex_);
            loading_ = true;
            view_demand_ = {};
            view_source_ = 0;
            const auto earliest = first_room_archive_cue(loading_source);
            std::erase_if(room_preloads_, [&](const auto& cue) { return cue.source < earliest; });
        }
        changed_.notify_all();
    }

    void finish_view_loading() {
        {
            std::lock_guard lock(mutex_);
            loading_ = false;
            room_preloads_.clear();
        }
        changed_.notify_all();
    }

    bool poll(OffscreenRenderer& renderer, std::vector<MeshUse>& meshes, LiveUploadScope scope,
              size_t max_background_bytes, LiveTextureStaging& staging) {
        collect_requests();
        const bool background = scope != LiveUploadScope::required;
        if (background ? loading_ || !max_background_bytes : !loading_) return false;
        const auto budget = background ? std::optional{max_background_bytes} : std::nullopt;
        const auto poll_ready = [&](bool visible_only) {
            auto result = select_upload(visible_only, budget, renderer, staging);
            return result && commit_result(renderer, meshes, std::move(*result), max_background_bytes,
                                           scope == LiveUploadScope::visible);
        };
        if (!background) {
            for (auto& slot : stages_)
                if (slot.asset && transition_ready(slot.asset->result))
                    return commit_staged(slot, renderer, meshes, max_background_bytes, staging);
            return poll_ready(true);
        }

        const bool visible = scope == LiveUploadScope::visible;
        std::array<bool, 2> polled{};
        const auto advance_stages = [&] {
            for (size_t i = 0; i < stages_.size(); ++i) {
                auto& slot = stages_[i];
                if (polled[i] || !slot.asset || required_result(slot.asset->result) != visible) continue;
                if (poll_staged(slot, renderer, meshes, max_background_bytes, staging)) return true;
                polled[i] = slot.asset.has_value();
            }
            return false;
        };
        if (visible)
            return advance_stages() || poll_ready(true) || advance_stages() ||
                   upload_animated_view(renderer, meshes, max_background_bytes, true);
        if (advance_stages()) return true;
        if (upload_animated_view(renderer, meshes, max_background_bytes)) return true;
        return poll_ready(false) || advance_stages();
    }

    LiveSceneView scene_view(const TypedSceneFrame& frame) {
        collect_requests();
        LiveSceneView result;
        for (const auto& instance : frame.instances) {
            if (!(instance.mesh & asset_channel::dynamic_bit)) continue;
            const auto id = furnishing_visibility::asset_index(instance.mesh);
            if (id >= entries_.size() || entries_[id].role != ViewRole::room_shell) continue;
            result.indoors = true;
            const auto& room = entries_[id].scene_room;
            if (!room) continue;
            if (result.room && result.room != room) return {.indoors = true};
            result.room = room;
        }
        return result;
    }

    size_t prioritize_view(const TypedSceneFrame& frame, bool loading, const LiveUploadView* approaching = nullptr,
                           bool menu_preview = false) {
        const LiveUploadView current(frame);
        {
            std::lock_guard lock(mutex_);
            for (const auto& [id, bounds] : decoded_bounds_) entries_[id].rigid_bounds = bounds;
            decoded_bounds_.clear();
        }
        LiveAssetViewDemand demand;
        if (!loading && frame.lighting && !frame.indoor_lighting)
            for (const auto id : movement_dust_)
                if (id != missing_asset && !entries_[id].range.finished) demand.prefer(id);
        const auto& resident = menu_preview ? preview_resident_ : previous_resident_;
        const bool live_skin = !loading && resident[skin_slot] != missing_asset &&
            std::ranges::any_of(frame.instances, [&](const auto& instance) {
            if (!(instance.mesh & asset_channel::dynamic_bit)) return false;
            const auto id = furnishing_visibility::asset_index(instance.mesh);
            return id < entries_.size() && entries_[id].slot == skin_slot;
        });
        for (const auto& instance : frame.instances) {
            if (!(instance.mesh & asset_channel::dynamic_bit)) continue;
            const auto id = furnishing_visibility::asset_index(instance.mesh);
            if (id >= entries_.size()) continue;
            const auto& entry = entries_[id];
            if (entry.watering_tool && watering_spray_ != missing_asset && !entries_[watering_spray_].range.finished)
                demand.prefer(watering_spray_);
            if (entry.watering_tool && watering_damp_ != missing_asset && !entries_[watering_damp_].range.finished)
                demand.prefer(watering_damp_);
            if (entry.net_tool && net_dust_ != missing_asset && !entries_[net_dust_].range.finished)
                demand.prefer(net_dust_);
            if (entry.shovel_tool)
                for (const auto dust : shovel_dust_)
                    if (dust != missing_asset && !entries_[dust].range.finished) demand.prefer(dust);
            if (entry.outdoor_fire && ignition_flame_ != missing_asset && !entries_[ignition_flame_].range.finished &&
                current.contains(instance, entry.rigid_bounds)) demand.prefer(ignition_flame_);
            if (entry.animated_base != missing_asset) {
                const auto& base = entries_[entry.animated_base];
                const bool visible = current.contains(instance, base.rigid_bounds);
                if (!visible && approaching && approaching->contains(instance, base.rigid_bounds)) {
                    if (!base.range.finished) demand.prefer(entry.animated_base);
                    if (!entry.range.finished || entry.animated_view == missing_asset) demand.prefer(id);
                }
                if (!base.range.finished) demand.add(entry.animated_base, visible);
                if (!entry.range.finished || entry.animated_view == missing_asset) demand.add(id, !loading && visible);
                continue;
            }
            if (entry.range.count) continue;
            const auto role = entry.role;
            const bool required = role == ViewRole::room_shell || role == ViewRole::resident ||
                                  current.contains(instance, entry.rigid_bounds);
            if (!required && !entry.range.finished && approaching && approaching->contains(instance, entry.rigid_bounds))
                demand.prefer(id);
            const auto substitute = entry.compatible_view_variant();
            const bool loaded_variant = substitute != missing_asset && entries_[substitute].range.count;
            const bool face_slot = entry.slot == eyes_slot || entry.slot == mouth_slot;
            const auto previous_face = live_skin && face_slot ? resident[entry.slot] : missing_asset;
            const bool loaded_face = previous_face != missing_asset && entries_[previous_face].range.count;
            if (required && !loading && !entry.range.finished) {
                demand.add(id, !loaded_variant && !loaded_face);
            } else if (required && substitute != missing_asset) {
                const auto& neutral = entries_[substitute].range;
                auto readiness = LiveAssetReadiness::pending;
                if (neutral.count) readiness = LiveAssetReadiness::ready;
                else if (neutral.finished) readiness = LiveAssetReadiness::unavailable;
                demand.require_variant(id, !entry.range.finished, substitute, readiness);
            } else if (!entry.range.finished) {
                demand.add(id, required);
            }
        }
        const auto waiting = demand.required_count();
        {
            std::lock_guard lock(mutex_);
            std::swap(view_demand_, demand);
            loading_ = loading;
            view_source_ = frame.id;
            room_preloads_.clear();
            resume_prefetch(0);
        }
        changed_.notify_all();
        return waiting;
    }

    void resolve(TypedSceneFrame& frame, std::span<const MeshUse> meshes, std::optional<uint32_t> line_mesh,
                 bool menu_preview = false) {
        if (!menu_preview && (frame.id < last_animated_frame_ || frame.id - last_animated_frame_ > 1))
            previous_animated_views_.clear();
        if (!menu_preview) last_animated_frame_ = frame.id;
        animated_views_.clear();
        ResidentParts requested = empty_resident;
        const auto references = std::ranges::count_if(frame.instances, [&](const auto& item) {
            if (!(item.mesh & asset_channel::dynamic_bit)) return false;
            if (shore_contact::pending(item.mesh)) return true;
            const auto id = furnishing_visibility::asset_index(item.mesh);
            if (id >= entries_.size()) collect_requests();
            if (id < entries_.size() && entries_[id].slot != no_resident_slot)
                requested[entries_[id].slot] = id;
            return true;
        });
        if (!references) {
            if (!menu_preview) previous_animated_views_.clear();
            return;
        }
        const bool live_skin = requested[skin_slot] != missing_asset;
        auto& resident = menu_preview ? preview_resident_ : previous_resident_;
        const auto appearance = live_skin ? resident_appearance(requested, resident) : requested;
        ResidentParts drawn = empty_resident;
        size_t remaining = NATIVE_SCENE_LIVE_MAX_INSTANCES - (frame.instances.size() - references);
        instances_.clear();
        palettes_.clear();
        foliage_.clear();
        surface_emission_motion_.clear();
        particle_material_motion_.clear();
        fishing_line::Anchor rod, bobber;
        InstanceMotionCursor<ParticleMaterialMotion> particle_motion(frame.particle_material_motion);
        InstanceMotionCursor<SurfaceEmissionMotion> emission_motion(frame.surface_emission_motion);
        for (size_t index = 0; index < frame.instances.size(); ++index) {
            auto item = frame.instances[index];
            const auto material_motion = emission_motion.take(index);
            const auto particles = particle_motion.take(index);
            const auto place_particle = [&](uint32_t mesh) {
                if (!particles.empty() && mesh < meshes.size() && meshes[mesh].particle_material_motion)
                    particle_material_motion_.push_back({static_cast<uint32_t>(instances_.size()), particles.front().shading});
            };
            const auto palette = frame.palette_offsets.empty() ? UINT32_MAX : frame.palette_offsets[index];
            const auto foliage = frame.foliage_v.empty() ? no_foliage : frame.foliage_v[index];
            if (!(item.mesh & asset_channel::dynamic_bit)) {
                if (!material_motion.empty() && item.mesh < meshes.size())
                    place_surface_emission_motion(surface_emission_motion_, material_motion, meshes[item.mesh],
                                                  static_cast<uint32_t>(instances_.size()));
                place_particle(item.mesh);
                instances_.push_back(item);
                palettes_.push_back(palette);
                foliage_.push_back(foliage);
                continue;
            }
            auto id = furnishing_visibility::asset_index(item.mesh);
            if (id >= entries_.size()) continue;
            const auto animated_asset = id;
            auto animated_view = entries_[id].animated_view;
            const auto animated_shape = entries_[id].animated_shape;
            if (entries_[id].animated_base != missing_asset) id = entries_[id].animated_base;
            if (live_skin && entries_[id].slot != no_resident_slot) {
                id = appearance[entries_[id].slot];
                if (id == missing_asset) continue;
            }
            const auto substitute = entries_[id].compatible_view_variant();
            if (!entries_[id].range.count && substitute != missing_asset) id = substitute;
            auto& entry = entries_[id];
            const auto& range = entry.range;
            if (!range.count || range.count > remaining) continue;
            uint32_t palette_start = UINT32_MAX;
            if (const auto& pose = range.pose) {
                if (palette >= frame.bone_palette.size() || pose->source_bones > frame.bone_palette.size() - palette)
                    throw std::invalid_argument("invalid live asset pose");
                if (pose->attachment >= 0) {
                    std::ranges::copy(frame.bone_palette[palette + pose->attachment].model, item.model);
                } else {
                    if (frame.bone_palette.size() + pose->binds.size() > frame_stream::max_bones) continue;
                    palette_start = static_cast<uint32_t>(frame.bone_palette.size());
                    for (const auto& bind : pose->binds) {
                        const auto world = frame.bone_palette[palette + bind.bone];
                        auto& transformed = frame.bone_palette.emplace_back();
                        for (size_t row = 0; row < 3; ++row)
                            for (size_t col = 0; col < 4; ++col) {
                                double value = col == 3 ? world.model[4 * row + 3] : 0;
                                for (size_t term = 0; term < 3; ++term)
                                    value += double(world.model[4 * row + term]) * bind.inverse[4 * term + col];
                                transformed.model[4 * row + col] = static_cast<float>(value);
                            }
                    }
                }
                if (pose->fishing_rod_tip && palette_start != UINT32_MAX) {
                    const auto matrices = std::span(frame.bone_palette).subspan(palette_start, pose->binds.size());
                    rod.observe(pose->fishing_line_item, fishing_line::skinned_point(*pose->fishing_rod_tip, matrices));
                }
                if (pose->fishing_float_bone >= 0) {
                    const auto& matrix = frame.bone_palette[palette + pose->fishing_float_bone].model;
                    bobber.observe(pose->fishing_line_item, {matrix[3], matrix[7], matrix[11]});
                }
            } else if (range.shared_palette) {
                if (!valid_palette_offset(palette, 30, frame.bone_palette.size()))
                    throw std::invalid_argument("invalid live resident expression palette");
                palette_start = palette;
            } else if (palette != UINT32_MAX) {
                throw std::invalid_argument("rigid live furniture supplied a bone palette");
            }
            remaining -= range.count;
            if (entries_[animated_asset].animated_base != missing_asset) {
                if (animated_view == missing_asset) {
                    const auto prior = std::ranges::find_if(previous_animated_views_, [&](const auto& view) {
                        return view.base == id && std::ranges::equal(view.transform, item.model);
                    });
                    if (prior != previous_animated_views_.end()) animated_view = prior->view;
                }
                if (animated_view != missing_asset) {
                    auto& placed = animated_views_.emplace_back();
                    placed.base = id;
                    placed.view = animated_view;
                    std::ranges::copy(item.model, placed.transform.begin());
                    if (animated_trace_)
                        std::cout << "live animated texture selected source=" << frame.id << " asset=" << animated_asset
                                  << " view=" << animated_view << " held="
                                  << (entries_[animated_asset].animated_view != animated_view) << '\n';
                }
            }
            if (face_trace_ && entry.slot != no_resident_slot) drawn[entry.slot] = id;
            if (!menu_preview && (!entry.last_placement || frame.id > entry.last_placement + 30)) {
                std::cout << "live asset " << (entry.last_placement ? "reused" : "placed") << " id=" << id
                          << " frame=" << frame.id << std::endl;
            }
            if (!menu_preview) entry.last_placement = frame.id;
            const auto visible = furnishing_visibility::mask(item.mesh);
            for (uint32_t offset = 0; offset < range.count; ++offset) {
                auto section = item;
                section.mesh = range.first + offset;
                const auto& base = meshes[section.mesh];
                if (!furnishing_visibility::visible(visible, base.furnishing_shape)) continue;
                if (entry.furnishing_texture_motion && base.furnishing_uv == FurnishingUvMotion::none)
                    std::ranges::fill(section.rgba, 1.f);
                // A tinted structure's instance color is the live TEV color: only its tinted sections read it.
                if (entry.field_tint && !base.park_tint) std::ranges::fill(section.rgba, 1.f);
                if (animated_view != missing_asset && base.animated_texture_shape == animated_shape)
                    section.mesh = animated_view;
                else if (base.animated_texture_unbound)
                    continue;
                const auto uses_foliage = meshes[section.mesh].foliage;
                const auto ordinate = entry.rooted_crop && !uses_foliage ? no_foliage : foliage;
                if (!valid_foliage_ordinate(ordinate, uses_foliage))
                    throw std::invalid_argument("invalid live asset palette ordinate");
                if (range.aquarium) {
                    const float reflection = meshes[section.mesh].aquarium_back_reflectance;
                    std::fill_n(section.rgba, 3, 1.f);
                    if (reflection > 0.f) {
                        for (size_t axis = 0; axis < 3; ++axis) {
                            const float linear = std::clamp(item.rgba[axis] * reflection, 0.f, 1.f);
                            section.rgba[axis] = linear <= 0.0031308f ? 12.92f * linear :
                                1.055f * std::pow(linear, 1.f / 2.4f) - 0.055f;
                        }
                    }
                }
                const bool skinned = meshes[section.mesh].joints != 0;
                if (!material_motion.empty())
                    place_surface_emission_motion(surface_emission_motion_, material_motion, meshes[section.mesh],
                                                  static_cast<uint32_t>(instances_.size()));
                if (skinned) {
                    constexpr std::array<float, 12> identity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
                    std::ranges::copy(identity, section.model);
                }
                place_particle(section.mesh);
                instances_.push_back(section);
                palettes_.push_back(skinned ? palette_start : UINT32_MAX);
                foliage_.push_back(ordinate);
            }
        }
        if (line_mesh && remaining) {
            if (const auto line = fishing_line::placement(*line_mesh, rod, bobber, frame.camera)) {
                instances_.push_back(*line);
                palettes_.push_back(UINT32_MAX);
                foliage_.push_back(no_foliage);
                if (fishing_line_trace_) {
                    std::cout << "live fishing line frame=" << frame.id << " item=" << rod.item
                              << " tip=" << rod.position[0] << ',' << rod.position[1] << ',' << rod.position[2]
                              << " bobber=" << bobber.position[0] << ',' << bobber.position[1] << ','
                              << bobber.position[2] << '\n';
                }
            }
        }
        if (face_trace_) {
            for (const auto slot : {eyes_slot, mouth_slot}) {
                if (requested[slot] == missing_asset) continue;
                std::cout << "live face frame=" << frame.id << " requested=" << requested[slot]
                          << " drawn=" << drawn[slot] << '\n';
            }
        }
        instances_.swap(frame.instances);
        if (!frame.palette_offsets.empty()) palettes_.swap(frame.palette_offsets);
        if (!frame.foliage_v.empty()) foliage_.swap(frame.foliage_v);
        surface_emission_motion_.swap(frame.surface_emission_motion);
        particle_material_motion_.swap(frame.particle_material_motion);
        if (!menu_preview) animated_views_.swap(previous_animated_views_);
    }

    void resolve_menu_preview(TypedSceneFrame& frame, std::span<const MeshUse> meshes) {
        if (!frame.menu_preview) {
            preview_resident_ = empty_resident;
            return;
        }
        auto& preview = *frame.menu_preview;
        TypedSceneFrame model{.id = frame.id, .width = frame.width, .height = frame.height, .camera = preview.camera,
            .instances = std::move(preview.instances), .palette_offsets = std::move(preview.palette_offsets),
            .bone_palette = std::move(preview.bone_palette)};
        collect_view_requests();
        prioritize_view(model, false, nullptr, true);
        resolve(model, meshes, std::nullopt, true);
        preview.instances = std::move(model.instances);
        preview.palette_offsets = std::move(model.palette_offsets);
        preview.bone_palette = std::move(model.bone_palette);
    }

private:
    static void remove_unsupported_block_textures(const OffscreenRenderer& renderer, Scene& scene,
                                                   std::vector<StreamedTextureDigest>& digests) {
        const auto unavailable = [&](const Texture& texture) {
            return texture_block_bytes(texture) && !renderer.supports_streamed_block_texture(texture);
        };
        if (std::ranges::none_of(scene.textures, unavailable)) return;
        std::vector<bool> remove(scene.textures.size());
        for (size_t i = 0; i < scene.textures.size(); ++i) remove[i] = unavailable(scene.textures[i]);
        // Park map slots belong to this material's optional lighting bundle.
        for (const auto& mesh : scene.meshes) {
            if (const auto& park = mesh.park_surface;
                park && (remove.at(park->albedo) || remove.at(park->normal) || remove.at(park->mix) ||
                         (park->opacity && remove.at(*park->opacity)))) {
                remove.at(park->albedo) = true;
                remove.at(park->normal) = true;
                remove.at(park->mix) = true;
                if (park->opacity) remove.at(*park->opacity) = true;
            }
        }
        std::vector<uint32_t> remap(scene.textures.size(), UINT32_MAX);
        std::vector<Texture> available;
        available.reserve(scene.textures.size());
        for (size_t i = 0; i < scene.textures.size(); ++i) {
            if (remove[i]) continue;
            remap[i] = static_cast<uint32_t>(available.size());
            digests[available.size()] = digests[i];
            available.push_back(std::move(scene.textures[i]));
        }
        digests.resize(available.size());
        std::erase_if(scene.meshes, [&](const Mesh& mesh) {
            if (const auto& gradient = mesh.furnishing_gradient;
                gradient && (remap.at(gradient->normal) == UINT32_MAX || remap.at(gradient->mix) == UINT32_MAX))
                return true;
            if (const auto& grass = mesh.park_grass;
                grass && std::ranges::any_of(std::array{grass->normal, grass->mix, grass->gradation, grass->edge_gradation},
                    [&](uint32_t texture) { return remap.at(texture) == UINT32_MAX; })) return true;
            const auto& water = mesh.furnishing_water;
            const auto& museum = mesh.museum_water;
            const auto missing = [&](uint32_t texture) { return remap.at(texture) == UINT32_MAX; };
            if (const auto opacity = mesh.furnishing_opacity;
                opacity && (missing(*opacity) || (mesh.texture && missing(*mesh.texture)))) return true;
            return (water && (missing(*mesh.texture) || missing(water->second_normal))) ||
                   (museum && (missing(*mesh.texture) || missing(museum->second_normal)));
        });
        for (auto& mesh : scene.meshes) {
            if (mesh.texture) *mesh.texture = remap.at(*mesh.texture);
            if (mesh.furnishing_opacity) *mesh.furnishing_opacity = remap.at(*mesh.furnishing_opacity);
            if (auto& water = mesh.furnishing_water) {
                water->second_normal = remap.at(water->second_normal);
                if (water->fog_ramp) *water->fog_ramp = remap.at(*water->fog_ramp);
            }
            if (auto& grass = mesh.park_grass) {
                grass->normal = remap.at(grass->normal);
                grass->mix = remap.at(grass->mix);
                grass->gradation = remap.at(grass->gradation);
                grass->edge_gradation = remap.at(grass->edge_gradation);
            }
            if (auto& water = mesh.museum_water) water->second_normal = remap.at(water->second_normal);
            if (mesh.emissive) mesh.emissive->mask = remap.at(mesh.emissive->mask);
            if (mesh.foliage) {
                mesh.foliage->gray = remap.at(mesh.foliage->gray);
                mesh.foliage->gradient = remap.at(mesh.foliage->gradient);
                if (mesh.foliage->opacity) *mesh.foliage->opacity = remap.at(*mesh.foliage->opacity);
            }
            if (auto& gradient = mesh.furnishing_gradient) {
                gradient->normal = remap.at(gradient->normal);
                gradient->mix = remap.at(gradient->mix);
            }
            if (mesh.soft_depth && mesh.soft_depth->view_glass) {
                auto& glass = mesh.soft_depth->view_glass;
                glass->normal = remap.at(glass->normal);
                if (glass->normal == UINT32_MAX) mesh.soft_depth.reset();
            }
            if (mesh.resident_face) {
                auto& face = *mesh.resident_face;
                face.normal = remap.at(face.normal);
                if (face.normal == UINT32_MAX) {
                    mesh.resident_face.reset();
                    mesh.surface_normals.clear();
                    mesh.surface_tangents.clear();
                } else {
                    face.albedo = remap.at(face.albedo);
                    face.mix = remap.at(face.mix);
                }
            }
            if (auto& park = mesh.park_surface) {
                park->normal = remap.at(park->normal);
                if (park->normal == UINT32_MAX) discard_park_surface(mesh);
                else {
                    park->albedo = remap.at(park->albedo);
                    park->mix = remap.at(park->mix);
                    if (park->opacity) *park->opacity = remap.at(*park->opacity);
                }
            }
            if (mesh.soft_depth && mesh.soft_depth->particle_surface) {
                auto& particle = *mesh.soft_depth->particle_surface;
                particle.secondary_texture = remap.at(particle.secondary_texture);
                if (particle.mask_texture) *particle.mask_texture = remap.at(*particle.mask_texture);
            }
            if (!mesh.surface_emission) continue;
            auto& material = *mesh.surface_emission;
            material.texture = remap.at(material.texture);
            if (material.opacity) *material.opacity = remap.at(*material.opacity);
            if (material.edge) {
                material.edge->normal = remap.at(material.edge->normal);
                if (material.edge->normal == UINT32_MAX) {
                    material.edge.reset();
                    mesh.surface_normals.clear();
                    mesh.surface_tangents.clear();
                }
            }
        }
        scene.textures = std::move(available);
    }

    enum class ViewRole : uint8_t { background, room_shell, resident };
    enum ResidentSlot : uint8_t { no_resident_slot, skin_slot, eyes_slot, mouth_slot, socks_slot, cheeks_slot,
                                  left_ear_slot, right_ear_slot, nose_slot, resident_slot_count };
    using ResidentParts = std::array<uint32_t, resident_slot_count>;
    static constexpr auto missing_asset = UINT32_MAX;
    static constexpr ResidentParts empty_resident{
        missing_asset, missing_asset, missing_asset, missing_asset, missing_asset,
        missing_asset, missing_asset, missing_asset, missing_asset};

    static ResidentSlot resident_slot(const asset_channel::Asset& asset) {
        using asset_channel::Kind;
        if (asset.kind == Kind::resident_skin) return skin_slot;
        if (asset.kind == Kind::socks) return socks_slot;
        if (asset.kind == Kind::face)
            return asset_channel::Asset::name(asset.model).starts_with("mEye_") ? eyes_slot : mouth_slot;
        if (asset.kind == Kind::resident_detail) {
            const auto shape = asset_channel::Asset::name(asset.model);
            if (shape == "Body__mCheek") return cheeks_slot;
            if (shape == "EarL__mSkin") return left_ear_slot;
            if (shape == "EarR__mSkin") return right_ear_slot;
            return nose_slot;
        }
        return no_resident_slot;
    }

    static ViewRole view_role(const asset_channel::Asset& asset, ResidentSlot slot) {
        using asset_channel::Kind;
        if (asset.kind == Kind::room_surface || asset.kind == Kind::room_environment ||
            (asset.kind == Kind::field && !asset_channel::facility_shell(asset_channel::Asset::name(asset.model)).empty()))
            return ViewRole::room_shell;
        if (slot != no_resident_slot || asset.kind == Kind::hair || asset.kind == Kind::clothing ||
            (asset.kind == Kind::held_tool && asset_channel::Asset::name(asset.model) != "Sub") ||
            (asset.kind == Kind::custom_shirt && asset.item_id != 0) || asset.kind == Kind::face_paint)
            return ViewRole::resident;
        return ViewRole::background;
    }

    static std::optional<LiveRoomIdentity> scene_room(const asset_channel::Asset& asset) {
        const auto model = asset_channel::Asset::name(asset.model);
        const bool facility_root = asset.kind == asset_channel::Kind::field && asset_channel::facility_shell(model) == model;
        const bool floor = asset.kind == asset_channel::Kind::room_surface && asset_channel::room_floor(model);
        if (facility_root || floor) return LiveRoomIdentity{asset.model};
        return {};
    }

    using FaceKey = std::tuple<std::array<char, 64>, uint32_t, uint64_t, uint64_t, uint64_t>;
    using ActorSectionKey = std::tuple<std::array<char, 64>, std::array<char, 64>, uint32_t, uint32_t>;
    using ActorExpressionKey = std::tuple<ActorSectionKey, uint64_t, uint64_t>;

    static FaceKey face_key(const asset_channel::Asset& asset) {
        return {asset.model, asset.item_id, asset.body_digest, asset.fabric_digest, asset_channel::face_normal_digest(asset)};
    }

    static ActorSectionKey actor_section_key(const asset_channel::Asset& asset) {
        return {asset.archive, asset.model, asset.item_id, asset.bone_count};
    }

    static ActorExpressionKey actor_expression_key(const asset_channel::Asset& asset) {
        return {actor_section_key(asset), asset.body_digest, asset.fabric_digest};
    }

    bool reuse_expression(uint32_t index, const asset_channel::Asset& asset) {
        if (asset.kind == asset_channel::Kind::face) {
            const auto found = prepared_faces_.find(face_key(asset));
            if (found == prepared_faces_.end()) return false;
            entries_[index].range = {found->second, 1, {}, true, true};
            std::cout << "live face ready " << asset_channel::Asset::name(asset.model) << " id=" << index << " from cache\n";
            return true;
        }
        if (asset.kind != asset_channel::Kind::villager || !asset.body_digest) return false;
        const auto found = prepared_actor_expressions_.find(actor_expression_key(asset));
        if (found == prepared_actor_expressions_.end()) return false;
        entries_[index].range = found->second;
        if (face_trace_)
            std::cout << "live actor expression ready " << asset_channel::Asset::name(asset.model)
                      << " shape=" << asset.item_id << " id=" << index << " from cache\n";
        return true;
    }

    void collect_requests() {
        const auto count = registry_.size();
        if (entries_.size() >= count) return;
        std::lock_guard lock(mutex_);
        while (entries_.size() < count) {
            const auto index = static_cast<uint32_t>(entries_.size());
            const auto asset = registry_.at(index);
            auto& entry = entries_.emplace_back();
            if (asset.kind == asset_channel::Kind::outfit_texture) {
                outfit_archives_.emplace_back(asset_channel::Asset::name(asset.archive));
                continue;
            }
            entry.slot = resident_slot(asset);
            entry.role = view_role(asset, entry.slot);
            if (entry.role == ViewRole::room_shell) entry.scene_room = scene_room(asset);
            if (asset.kind == asset_channel::Kind::animated_texture) {
                const auto base = static_cast<uint32_t>(asset.fabric_digest - 1);
                if (base >= index) continue;
                const auto original = registry_.at(base);
                if ((original.kind != asset_channel::Kind::furniture && original.kind != asset_channel::Kind::field) ||
                    original.archive != asset.archive || original.model != asset.model ||
                    original.bone_count != asset.bone_count) continue;
                entry.animated_base = base;
                entry.animated_shape = asset.animated_binding().shape;
            }
            if (asset.kind == asset_channel::Kind::villager) {
                const auto key = actor_section_key(asset);
                if (!asset.body_digest) villager_sections_.insert_or_assign(key, index);
                else if (const auto neutral = villager_sections_.find(key); neutral != villager_sections_.end())
                    entry.villager_neutral = neutral->second;
            }
            if (reuse_expression(index, asset)) continue;
            if (asset.kind == asset_channel::Kind::villager && asset.body_digest)
                std::erase_if(actor_warm_queue_, [&](const auto& pending) { return pending.asset.same_registration(asset); });
            if (television_program::model(asset_channel::Asset::name(asset.model))) {
                const auto key = std::tuple{asset.model, asset.body, asset.body_digest, asset.bone_count};
                if (asset.kind == asset_channel::Kind::furniture) televisions_.insert_or_assign(key, index);
                else if (asset.kind == asset_channel::Kind::television) {
                    const auto found = televisions_.find(key);
                    if (found != televisions_.end()) entry.television_neutral = found->second;
                }
            }
            const auto model = asset_channel::Asset::name(asset.model);
            entry.watering_tool = asset.kind == asset_channel::Kind::held_tool && model.starts_with("ToolWatering");
            entry.net_tool = asset.kind == asset_channel::Kind::held_tool && model.starts_with("ToolNet");
            entry.shovel_tool = asset.kind == asset_channel::Kind::held_tool && model.starts_with("ToolScoop");
            entry.rooted_crop = asset.kind == asset_channel::Kind::rooted_crop;
            entry.furnishing_texture_motion = asset.kind == asset_channel::Kind::furniture &&
                furnishing_texture_motion_profile(model);
            entry.field_tint = asset.kind == asset_channel::Kind::field && field_material_tint::profile(model);
            entry.outdoor_fire = asset.kind == asset_channel::Kind::furniture &&
                std::ranges::any_of(furnishing_flame::effects, [&](const auto& effect) {
                    return effect.style != furnishing_flame::Style::fireplace && model == effect.model;
                });
            if (asset.kind == asset_channel::Kind::reaction_particle && model == watering_particles::name)
                watering_spray_ = index;
            if (asset.kind == asset_channel::Kind::reaction_particle && model == watering_particles::damp_name)
                watering_damp_ = index;
            if (asset.kind == asset_channel::Kind::reaction_particle) {
                if (model == fire_ignition::asset) ignition_flame_ = index;
                if (const auto* profile = field_bursts::named(model)) {
                    if (model == "Net_StopSmoke") net_dust_ = index;
                    else movement_dust_[profile - field_bursts::profiles.data()] = index;
                }
                if (const auto* contact = shovel_contact::find(model))
                    shovel_dust_[contact - shovel_contact::effects.data()] = index;
                if (const auto* opening = shovel_opening::material(model, asset.item_id))
                    shovel_dust_[shovel_contact::effects.size() + (opening - shovel_opening::materials.data())] = index;
            }
            const bool room_floor = asset.kind == asset_channel::Kind::room_surface && asset_channel::room_floor(model);
            const bool tool_part = asset.kind == asset_channel::Kind::held_tool && model == "Sub";
            if (room_floor || tool_part || asset.kind == asset_channel::Kind::custom_shirt ||
                asset.kind == asset_channel::Kind::face ||
                asset.kind == asset_channel::Kind::reaction_particle ||
                asset.kind == asset_channel::Kind::fireplace ||
                asset.kind == asset_channel::Kind::ground_design || asset.kind == asset_channel::Kind::clothing_display ||
                (asset.kind == asset_channel::Kind::field && !asset_channel::facility_shell(model).empty()))
                scene_queue_.push_front({index, asset, {}});
            else if (asset.kind == asset_channel::Kind::room_surface || asset.kind == asset_channel::Kind::hair ||
                     asset.kind == asset_channel::Kind::held_tool || asset.kind == asset_channel::Kind::clothing ||
                     asset.kind == asset_channel::Kind::face_paint ||
                     entry.slot != no_resident_slot)
                scene_queue_.push_back({index, asset, {}});
            else if (asset.kind == asset_channel::Kind::furniture) {
                // Furniture registrations come from the room evaluator. Keep them ahead of exterior preloads.
                const auto exterior = std::ranges::find_if(queue_, [](const auto& pending) {
                    return pending.asset.kind != asset_channel::Kind::furniture;
                });
                queue_.insert(exterior, {index, asset, {}});
            } else {
                queue_.push_back({index, asset, {}});
            }
        }
        changed_.notify_all();
    }

    ResidentParts resident_appearance(const ResidentParts& requested, ResidentParts& previous) {
        const auto loaded = [&](uint32_t id) { return id != missing_asset && entries_[id].range.count != 0; };
        const auto current_skin = previous[skin_slot];
        if (current_skin != missing_asset && current_skin != requested[skin_slot]) {
            if (!loaded(requested[skin_slot]) || !std::ranges::all_of(requested, [&](uint32_t id) {
                    return id == missing_asset || entries_[id].range.finished;
                })) return previous;
            previous = empty_resident;
        }
        for (size_t slot = skin_slot; slot < requested.size(); ++slot)
            if (loaded(requested[slot])) previous[slot] = requested[slot];
        return previous;
    }

    using Bind = GameSkinBinding;
    struct Pose {
        uint32_t source_bones;
        int32_t attachment;
        std::vector<Bind> binds;
        int32_t fishing_float_bone{-1};
        uint32_t fishing_line_item{};
        std::optional<GameSkinnedPoint> fishing_rod_tip;
    };
    struct Result {
        uint32_t index{};
        asset_channel::Asset asset;
        std::optional<Scene> scene;
        std::optional<Pose> pose;
        bool warm{};
        std::vector<StreamedTextureDigest> texture_digests;
        std::optional<Texture> animated_texture;
        bool has_upload_bounds{}, staging_failed{};
    };
    struct Range {
        uint32_t first{}, count{};
        std::optional<Pose> pose;
        bool shared_palette{};
        bool finished{};
        bool aquarium{};
    };
    struct Entry {
        Range range;
        ViewRole role{ViewRole::background};
        std::optional<LiveRoomIdentity> scene_room;
        ResidentSlot slot{no_resident_slot};
        uint32_t villager_neutral{missing_asset}, television_neutral{missing_asset};
        uint32_t compatible_view_variant() const {
            return villager_neutral != missing_asset ? villager_neutral : television_neutral;
        }
        uint64_t last_placement{};
        uint32_t animated_base{missing_asset}, animated_shape{missing_asset}, animated_view{missing_asset};
        std::optional<rigid_bounds::Bounds> rigid_bounds;
        bool watering_tool{}, net_tool{}, shovel_tool{}, outdoor_fire{}, rooted_crop{}, furnishing_texture_motion{};
        bool field_tint{};
    };

    struct PlacedAnimatedView {
        uint32_t base, view;
        std::array<float, 12> transform;
    };

    bool upload_animated_view(OffscreenRenderer& renderer, std::vector<MeshUse>& meshes, size_t budget,
                              bool visible_only = false) {
        const auto ready = std::ranges::find_if(animated_uploads_, [&](const auto& result) {
            return (!visible_only || required_result(result)) &&
                   entries_[entries_[result.index].animated_base].range.finished && upload_bytes(result) <= budget;
        });
        if (ready == animated_uploads_.end()) return false;
        Result result = std::move(*ready);
        animated_uploads_.erase(ready);
        auto& entry = entries_[result.index];
        const auto& base = entries_[entry.animated_base].range;
        if (!base.count) return true;
        const auto parts = std::span(meshes).subspan(base.first, base.count);
        const auto found = std::ranges::find(parts, entry.animated_shape, &MeshUse::animated_texture_shape);
        if (found == parts.end()) return true;
        auto use = *found;
        const auto original = base.first + static_cast<uint32_t>(found - parts.begin());
        const auto model = asset_channel::Asset::name(result.asset.model);
        const auto* profile = animated_texture_profile(model);
        if (!profile) return true;
        try {
            const auto view = renderer.register_animated_texture_view(original, entry.animated_shape, profile->target,
                                                                      *result.animated_texture);
            if (view != meshes.size()) throw std::logic_error("animated texture view IDs are misaligned");
            use.animated_texture_unbound = false;
            meshes.push_back(use);
            entry.animated_view = view;
            std::cout << "live animated texture uploaded " << model
                      << " shape=" << entry.animated_shape << " asset=" << result.index << " base=" << original
                      << " view=" << view << '\n';
        } catch (const std::length_error& error) {
            std::cerr << "animated texture view unavailable " << error.what() << '\n';
        } catch (const std::invalid_argument& error) {
            std::cerr << "animated texture view unavailable " << error.what() << '\n';
        }
        return true;
    }

    Scene fetch_wardrobe(Result& request, const GameAssetArchive::ArchiveLookup& lookup) {
        using asset_channel::Asset;
        constexpr std::pair<std::string_view, std::string_view> wearables[]{
            {"cap", "Cap"}, {"accessory", "Accessory"}, {"shoes", "Shoes"}, {"bag", "Bag"},
        };
        const auto& asset = request.asset;
        const bool custom = asset.kind == asset_channel::Kind::custom_shirt;
        const auto model = Asset::name(asset.model);
        const auto category = Asset::name(asset.archive);
        std::string_view resource = "TopsTexTopYshirtsmydesignNNormal";
        std::optional<design_channel::Pixels> design;
        if (custom) {
            design = design_channel::read(channel_, asset.body_digest);
            if (!design) throw std::runtime_error("missing live design pixels");
        } else {
            if (!item_resources_) item_resources_.emplace(romfs_);
            resource = item_resources_->name(asset.item_id);
        }
        std::optional<DecodedGameModel> decoded;
        if (category == "tops" || category == "bottoms") {
            const auto material = category == "tops" ? "mTops" : "mBottoms";
            decoded = open_archive(model).garment(model, asset.bone_count, material, resource,
                design ? std::span<const uint8_t>(*design) : std::span<const uint8_t>{}, park_surfaces_, lookup);
        } else {
            const auto category_entry = std::ranges::find_if(wearables, [&](const auto& entry) {
                return entry.first == category;
            });
            if (category_entry == std::end(wearables) || resource != model || !model.starts_with(category_entry->second))
                throw std::invalid_argument("invalid wardrobe resource");
            decoded = open_archive(model).wearable(model, asset.bone_count, Asset::name(asset.body), park_surfaces_);
        }
        if (!decoded) throw std::runtime_error("unsupported authored wardrobe sections");
        std::ostringstream trace;
        trace << "live " << (custom ? "custom shirt" : "clothing") << " decoded " << model << " item=" << asset.item_id
              << " archive=" << resource << " joints=" << decoded->bindings.size() << " in C++\n";
        request.pose = Pose{asset.bone_count, decoded->attachment, std::move(decoded->bindings)};
        std::cout << trace.str() << std::flush;
        return std::move(decoded->scene);
    }

    static uint64_t first_room_archive_cue(uint64_t loading_source) {
        constexpr uint64_t cue_lead = 8;
        return loading_source > cue_lead ? loading_source - cue_lead : 0;
    }

    struct RoomArchiveCue {
        std::string name;
        uint32_t source{};
        asset_channel::ArchiveLoadPriority priority{};
    };

    GameAssetArchive open_archive(std::string_view name) {
        uint32_t preloaded_from = 0;
        auto archive = archives_.open(name, &preloaded_from);
        if (preloaded_from)
            std::osyncstream(std::cout) << "live room archive reused " << name << " opened_source=" << preloaded_from << '\n';
        return archive;
    }

    Scene fetch_actor(Result& request) {
        using asset_channel::Asset;
        const auto& asset = request.asset;
        const auto name = Asset::name(asset.model);
        const auto kind = asset.kind == asset_channel::Kind::villager_outfit ? ActorAssetKind::outfit :
            asset.kind == asset_channel::Kind::npc_attachment ? ActorAssetKind::attachment : ActorAssetKind::body;
        std::vector<std::string> opened;
        if (kind == ActorAssetKind::outfit) {
            std::lock_guard lock(mutex_);
            opened = outfit_archives_;
        }
        const auto archive = open_archive(Asset::name(asset.archive));
        const auto opacity = asset.villager_mouth_bindings() ? 0 : asset.fabric_digest;
        auto decoded = archive.actor_section({kind, asset.bone_count, asset.item_id, asset.body_digest,
                                              opacity, opened, actor_block_albedo_, park_surfaces_});
        if (!decoded) throw std::runtime_error("unsupported authored actor section");
        const auto label = kind == ActorAssetKind::attachment ? "NPC attachment" :
            kind == ActorAssetKind::outfit && asset_channel::special_outfit_model(name) ? "NPC outfit" : "villager";
        if (kind == ActorAssetKind::body && !asset.body_digest &&
            (decoded->material == "mEye" || decoded->material == "mMouth")) {
            try {
                queue_actor_expressions(asset, archive);
            } catch (const std::exception& error) {
                std::cerr << "live actor expression preload unavailable " << name << ' ' << error.what() << '\n';
            }
        }
        std::ostringstream trace;
        trace << "live " << label << " decoded " << name << " shape=" << asset.item_id
              << " material=" << decoded->material << " albedo=" << decoded->albedo
              << " archive=" << decoded->texture_archive;
        const auto& albedo = decoded->model.scene.textures.front();
        if (albedo.bc7) trace << " mip_levels=" << albedo.lower_mips.size() + 1 << " format=BC7";
        trace << " in C++\n";
        if (decoded->model.scene.meshes.front().park_surface) {
            const auto family = kind == ActorAssetKind::attachment ? "NPC Park attachment" : "villager Park outfit";
            trace << "live " << family << ' ' << name << " shape=" << asset.item_id
                  << " archive=" << decoded->texture_archive << '\n';
        }
        request.pose = Pose{asset.bone_count, decoded->model.attachment, std::move(decoded->model.bindings)};
        std::cout << trace.str() << std::flush;
        return std::move(decoded->model.scene);
    }

    void queue_actor_expressions(const asset_channel::Asset& neutral, const GameAssetArchive& archive) {
        constexpr size_t warm_limit = 48;
        if (actor_warm_scheduled_ >= warm_limit || !actor_expression_families_.insert(actor_section_key(neutral)).second)
            return;
        const auto bindings = archive.actor_expression_bindings(neutral.bone_count, neutral.item_id);
        std::lock_guard lock(mutex_);
        for (const auto& [color, opacity] : bindings) {
            auto variant = neutral;
            variant.body_digest = color;
            variant.fabric_digest = opacity;
            actor_warm_queue_.push_back({0, variant, {}, {}, true});
            if (++actor_warm_scheduled_ == warm_limit) break;
        }
    }

    void queue_expression_family(const asset_channel::Asset& active, const std::string& archive) {
        // Bound speculative uploads across resident appearance changes.
        constexpr size_t warm_limit = 50;
        const bool signed_normals = asset_channel::face_normal_digest(active) != 0;
        if (warm_scheduled_ >= warm_limit || !expression_families_.emplace(archive, active.item_id, signed_normals).second)
            return;
        using asset_channel::Asset;
        const auto textures = open_archive(archive);
        const bool eye = Asset::name(active.model).starts_with("mEye_");
        const auto bindings = textures.resident_expression_bindings(eye, signed_normals);
        std::lock_guard lock(mutex_);
        for (const auto& binding : bindings) {
            auto asset = active;
            Asset::assign(asset.model, binding.expression);
            Asset::assign(asset.body, archive);
            asset.body_digest = binding.albedo;
            asset.fabric_digest = binding.mix;
            asset_channel::assign_face_normal(asset, binding.normal);
            if (asset.same_registration(active)) continue;
            face_warm_queue_.push_back({0, asset, {}, {}, true});
            if (++warm_scheduled_ == warm_limit) break;
        }
    }

    Scene fetch(Result& request) {
        using asset_channel::Asset;
        using asset_channel::Kind;
        const auto& asset = request.asset;
        const GameAssetArchive::ArchiveLookup lookup = [this](std::string_view name) { return open_archive(name); };
        if (asset.kind == Kind::house) {
            const auto model = Asset::name(asset.model);
            if (asset.item_id == asset_channel::house_snow_attachment) {
                auto scene = open_archive(model).house_snow(model);
                std::cout << "live house snow decoded " << model << " in C++\n" << std::flush;
                return scene;
            }
            if (asset.item_id == asset_channel::house_curtain_attachment) {
                auto decoded = open_archive(Asset::name(asset.archive)).house_curtain(model, asset.bone_count);
                if (!decoded) throw std::runtime_error("no supported authored house curtain");
                request.pose = Pose{asset.bone_count, decoded->attachment, std::move(decoded->bindings)};
                std::cout << "live house curtain decoded " << model << " in C++\n" << std::flush;
                return std::move(decoded->scene);
            }
            auto scene = open_archive(Asset::name(asset.archive)).house_exterior(model, asset.bone_count, asset.item_id,
                                                                               park_surfaces_);
            std::ostringstream trace;
            trace << "live house decoded " << model << " attachment=" << asset.item_id << " in C++\n";
            std::cout << trace.str() << std::flush;
            return scene;
        }
        if (asset.kind == Kind::clothing_display) {
            const auto name = Asset::name(asset.model);
            const auto* material = asset_channel::clothing_display_model(name);
            std::vector<std::string> opened;
            {
                std::lock_guard lock(mutex_);
                opened = outfit_archives_;
            }
            if (!material) throw std::runtime_error("unknown clothing display model");
            auto decoded = open_archive(name).clothing_display(material->material, asset.item_id, asset.body_digest,
                                                              asset.fabric_digest, opened);
            if (!decoded) throw std::runtime_error("no supported authored clothing display sections");
            std::ostringstream trace;
            trace << "live clothing display decoded " << name << " archive=" << decoded->texture_archive << " in C++\n";
            std::cout << trace.str() << std::flush;
            return std::move(decoded->scene);
        }
        if (asset.kind == Kind::road) {
            if (!roads_) roads_.emplace(romfs_);
            const auto road = roads_->model(asset.item_id);
            const auto field = open_archive("FldUnit");
            auto scene = open_archive("FldUnitRoad" + std::string(road.family)).road_surface(road, field);
            std::ostringstream trace;
            trace << "live road decoded " << road.name << " key=0x" << std::hex << asset.item_id << " in C++\n";
            std::cout << trace.str() << std::flush;
            return scene;
        }
        if (asset.kind == Kind::ground_design) {
            const auto pattern = design_channel::read(channel_, asset.body_digest);
            if (!pattern) throw std::runtime_error("missing live ground design pixels");
            auto scene = open_archive(Asset::name(asset.archive)).ground_design(*pattern);
            std::cout << "live ground design decoded in C++\n" << std::flush;
            return scene;
        }
        if (asset.kind == Kind::face_paint) {
            const auto pattern = design_channel::read(channel_, asset.body_digest);
            if (!pattern) throw std::runtime_error("missing live face paint pixels");
            auto scene = open_archive("PlayerBody").resident_face_paint(*pattern);
            std::cout << "live face paint decoded in C++\n" << std::flush;
            return scene;
        }
        if (asset.kind == Kind::hair) {
            const auto name = Asset::name(asset.model);
            auto decoded = open_archive(name).resident_hair(asset.bone_count, asset.item_id, Asset::name(asset.body),
                                                            Asset::name(asset.fabric));
            std::ostringstream trace;
            trace << "live hair decoded " << name << " coverage=" << asset.item_id << " joints=" << decoded.bindings.size()
                  << " in C++\n";
            request.pose = Pose{asset.bone_count, decoded.attachment, std::move(decoded.bindings)};
            std::cout << trace.str() << std::flush;
            return std::move(decoded.scene);
        }
        if (asset.kind == Kind::resident_detail) {
            const auto shape = Asset::name(asset.model);
            auto scene = open_archive("PlayerBody").resident_detail(shape, asset.item_id, Asset::name(asset.body),
                                                                   Asset::name(asset.fabric));
            std::ostringstream trace;
            trace << "live resident detail decoded " << shape << " selector=" << asset.item_id << " in C++\n";
            std::cout << trace.str() << std::flush;
            return scene;
        }
        if (asset.kind == Kind::island_flag || asset.kind == Kind::design_easel) {
            const auto pattern = design_channel::read(channel_, asset.body_digest);
            if (!pattern) throw std::runtime_error("missing live design pixels");
            const auto name = Asset::name(asset.archive);
            const auto archive = open_archive(name);
            std::ostringstream trace;
            if (asset.kind == Kind::island_flag) {
                auto decoded = archive.island_flag(asset.bone_count, *pattern);
                trace << "live island flag decoded archive=" << name << " joints=" << decoded.bindings.size()
                      << " in C++\n";
                request.pose = Pose{asset.bone_count, decoded.attachment, std::move(decoded.bindings)};
                std::cout << trace.str() << std::flush;
                return std::move(decoded.scene);
            }
            auto scene = archive.design_easel(asset.item_id, *pattern);
            trace << "live design easel decoded meshes=" << scene.meshes.size() << " in C++\n";
            std::cout << trace.str() << std::flush;
            return scene;
        }
        if (asset.kind == Kind::countdown)
            return open_archive(countdown_board).countdown_section(asset.item_id, Asset::name(asset.body));
        if (asset.kind == Kind::room_environment) {
            const auto name = Asset::name(asset.model);
            auto scene = open_archive(name).environment_backdrop(open_archive(room_environment::archive), asset.item_id);
            std::cout << "live room environment decoded " << name << " in C++\n" << std::flush;
            return scene;
        }
        if (asset.kind == Kind::television) {
            const auto model = Asset::name(asset.model);
            auto found = television_programs_.find(asset.fabric_digest);
            if (found == television_programs_.end()) {
                constexpr std::string_view suffix = ".Nin_NX_NVN.zs";
                for (const auto& path : std::filesystem::directory_iterator(romfs_ / "Model")) {
                    const auto filename = path.path().filename().string();
                    if (!filename.starts_with(television_program::prefix) || !filename.ends_with(suffix)) continue;
                    const auto name = std::string_view(filename).substr(0, filename.size() - suffix.size());
                    if (open_archive(name).television_program_signature(asset.item_id) != asset.fabric_digest) continue;
                    found = television_programs_.emplace(asset.fabric_digest, std::string(name)).first;
                    break;
                }
            }
            if (found == television_programs_.end()) throw std::runtime_error("missing authored television program");
            auto decoded = open_archive(model).television(open_archive(found->second), asset.item_id, asset.bone_count,
                                                          {Asset::name(asset.body), asset.body_digest});
            if (!decoded) throw std::runtime_error("unsupported authored television screen");
            if (asset.bone_count > 1)
                request.pose = Pose{asset.bone_count, decoded->bindings.empty() ? 0 : -1, std::move(decoded->bindings)};
            std::cout << "live television decoded " << model << " program=" << found->second
                      << " frames=" << asset.item_id << " in C++\n" << std::flush;
            return std::move(decoded->scene);
        }
        if (asset.kind == Kind::field || asset.kind == Kind::localized_sign || asset.kind == Kind::museum_exhibit) {
            const auto model = Asset::name(asset.model);
            const bool museum = asset.kind == Kind::museum_exhibit;
            if (museum) {
                if (!museum_exhibits_) museum_exhibits_.emplace(romfs_);
                if (!museum_exhibits_->contains(model))
                    throw std::runtime_error("missing authored museum exhibit");
            }
            const auto archive = open_archive(Asset::name(asset.archive));
            const auto body = Asset::name(asset.body);
            const bool sign = asset.kind == Kind::localized_sign;
            auto decoded = museum ? archive.museum_exhibit(*museum_exhibits_, model, asset.bone_count, asset.item_id) :
                sign ? archive.localized_sign(model, asset.bone_count, asset.item_id, {body, asset.body_digest}) :
                archive.field_model(model, asset.bone_count, {body, asset.body_digest},
                                    {Asset::name(asset.fabric), asset.fabric_digest}, asset.item_id, park_surfaces_,
                                    greenhouse_grass_preview_, field_block_albedo_);
            if (!decoded) throw std::runtime_error(museum ? "no supported authored exhibit sections" :
                                                           "no supported authored field sections");
            if (asset.bone_count > 1)
                request.pose = Pose{asset.bone_count, decoded->attachment, std::move(decoded->bindings)};
            std::ostringstream trace;
            const auto& [selected_body, selected_fabric] = decoded->variants;
            if (sign) {
                trace << "live localized sign decoded " << model << " shape=" << asset.item_id
                      << " archive=" << selected_body;
            } else {
                if (museum) trace << "live museum exhibit " << model << " bones=" << asset.bone_count << '\n';
                trace << "live asset decoded " << model << " body=" << (selected_body.empty() ? "-" : selected_body)
                      << " fabric=" << (selected_fabric.empty() ? "-" : selected_fabric)
                      << " meshes=" << decoded->scene.meshes.size();
                if (asset.item_id) trace << " shapes=0x" << std::hex << asset.item_id << std::dec;
            }
            const auto packed_albedos = std::ranges::count_if(decoded->scene.meshes, [&](const auto& mesh) {
                if (!mesh.texture || mesh.park_surface) return false;
                const auto& texture = decoded->scene.textures[*mesh.texture];
                return texture.bc1 && !texture.srgb && !texture.lower_mips.empty() && texture.anisotropic_4x;
            });
            if (packed_albedos) trace << " authored_albedo_mip_sections=" << packed_albedos;
            trace << " in C++\n";
            std::cout << trace.str() << std::flush;
            return std::move(decoded->scene);
        }
        if (asset.kind == Kind::villager || asset.kind == Kind::villager_outfit || asset.kind == Kind::npc_attachment)
            return fetch_actor(request);
        if (asset.kind == Kind::clothing || asset.kind == Kind::custom_shirt)
            return fetch_wardrobe(request, lookup);
        if (asset.kind == Kind::held_tool) {
            const auto model = Asset::name(asset.model);
            const auto active_shapes = Asset::name(asset.body);
            uint16_t mask = 0;
            if (!active_shapes.empty()) {
                const auto* end = active_shapes.data() + active_shapes.size();
                const auto parsed = std::from_chars(active_shapes.data(), end, mask, 16);
                if (parsed.ec != std::errc{} || parsed.ptr != end || !mask)
                    throw std::invalid_argument("invalid held-tool shape mask");
            }
            if (!item_resources_) item_resources_.emplace(romfs_);
            const auto resource = item_resources_->name(asset.item_id);
            auto decoded = open_archive(resource).held_tool(model, asset.bone_count, mask, asset.body_digest,
                                                            asset.fabric_digest, park_surfaces_, lookup);
            if (!decoded) throw std::runtime_error("unsupported authored held-tool sections");
            const auto& [body, fabric] = decoded->variants;
            std::ostringstream trace;
            trace << "live tool decoded " << model << " item=" << asset.item_id << " archive=";
            if (body.empty() && fabric.empty()) trace << resource;
            else {
                trace << (body.empty() ? fabric : body);
                if (!body.empty() && !fabric.empty()) trace << '+' << fabric;
            }
            trace << " joints=" << decoded->bindings.size();
            if (!active_shapes.empty()) trace << " shapes=" << active_shapes;
            trace << " in C++\n";
            request.pose = Pose{asset.bone_count, decoded->attachment, std::move(decoded->bindings),
                                decoded->fishing_float_bone, asset.item_id, std::move(decoded->fishing_rod_tip)};
            std::cout << trace.str() << std::flush;
            return std::move(decoded->scene);
        }
        if (asset.kind == Kind::face || asset.kind == Kind::resident_skin || asset.kind == Kind::socks) {
            const auto player_body = open_archive("PlayerBody");
            if (asset.kind == Kind::socks) {
                const auto item = asset.item_id & 0xffff;
                std::string_view resource;
                if (item) {
                    if (!item_resources_) item_resources_.emplace(romfs_);
                    resource = item_resources_->name(item);
                }
                auto scene = player_body.resident_socks(asset.item_id >> 16, resource, lookup);
                std::ostringstream trace;
                trace << "live socks decoded item=" << item << " archive="
                      << (resource.empty() ? "PlayerBody" : resource) << " in C++\n";
                std::cout << trace.str() << std::flush;
                return scene;
            }
            if (asset.kind == Kind::resident_skin) {
                auto scene = player_body.resident_skin(asset.item_id);
                std::cout << "live resident skin decoded selector=" << asset.item_id << " in C++" << std::endl;
                return scene;
            }
            const auto expression = Asset::name(asset.model);
            const auto normal_binding = asset_channel::face_normal_digest(asset);
            if (request.warm) {
                const auto textures = open_archive(Asset::name(asset.body));
                auto scene = player_body.resident_expression_from(textures, expression, asset.item_id,
                                                                 asset.body_digest, asset.fabric_digest, normal_binding);
                if (!scene) throw std::runtime_error("authored resident expression bindings changed during preload");
                return std::move(*scene);
            }
            auto decoded = player_body.resident_expression(expression, asset.item_id, Asset::name(asset.body),
                                                            asset.body_digest, asset.fabric_digest, normal_binding, lookup);
            if (!decoded) throw std::runtime_error("unsupported authored resident expression");
            std::ostringstream trace;
            trace << "live face decoded " << expression << " archive=" << decoded->texture_archive
                  << ".Nin_NX_NVN in C++\n";
            std::cout << trace.str() << std::flush;
            try {
                queue_expression_family(asset, decoded->texture_archive);
            } catch (const std::exception& error) {
                std::cerr << "live face preload unavailable " << decoded->texture_archive << ' ' << error.what() << '\n';
            }
            return std::move(decoded->scene);
        }
        const bool room = asset.kind == Kind::room_surface;
        if (room || asset.kind == Kind::furniture) {
            const auto model = Asset::name(asset.model);
            const auto body = Asset::name(asset.body);
            const auto fabric = Asset::name(asset.fabric);
            const auto archive = open_archive(Asset::name(asset.archive));
            auto decoded = room ? archive.room_surface(model, asset.bone_count, asset.item_id, body, park_surfaces_, lookup) :
                archive.furniture(model, asset.bone_count, {body, asset.body_digest}, {fabric, asset.fabric_digest},
                                  park_surfaces_, lookup);
            if (!decoded) throw std::runtime_error("unsupported authored room or furniture sections");
            if (asset.bone_count > 1)
                request.pose = Pose{asset.bone_count, decoded->bindings.empty() ? 0 : -1, std::move(decoded->bindings)};
            std::ostringstream trace;
            if (room) {
                trace << "live room surface decoded " << model << " shape=" << asset.item_id
                      << " finish=" << (body.empty() ? "-" : body);
            } else {
                const auto& [selected_body, selected_fabric] = decoded->variants;
                trace << "live asset decoded " << model << " body=" << (selected_body.empty() ? "-" : selected_body)
                      << " fabric=" << (selected_fabric.empty() ? "-" : selected_fabric)
                      << " meshes=" << decoded->scene.meshes.size();
            }
            trace << " in C++\n";
            std::cout << trace.str() << std::flush;
            return std::move(decoded->scene);
        }
        if (asset.kind == Kind::fireplace) {
            if (!reactions_) reactions_.emplace(romfs_);
            const auto name = Asset::name(asset.model);
            auto scene = reactions_->flame(name);
            std::cout << "live flame decoded " << name << " from original particle textures in C++\n" << std::flush;
            return scene;
        }
        if (asset.kind == Kind::fence_snow) {
            const auto model = Asset::name(asset.model);
            auto scene = open_archive(Asset::name(asset.archive)).fence_snow(model);
            std::cout << "live fence snow decoded " << model << " in C++\n" << std::flush;
            return scene;
        }
        if (asset.kind == Kind::winter_plant) {
            const auto model = Asset::name(asset.model);
            auto scene = open_archive(Asset::name(asset.archive)).winter_plant(model);
            std::cout << "live winter plant decoded " << model << " in C++\n" << std::flush;
            return scene;
        }
        if (asset.kind == Kind::rooted_crop) {
            const auto model = Asset::name(asset.model);
            auto scene = open_archive(Asset::name(asset.archive)).rooted_crop(model);
            std::cout << "live rooted crop decoded " << model << " in C++\n" << std::flush;
            return scene;
        }
        if (asset.kind == Kind::reaction_particle) {
            if (!reactions_) reactions_.emplace(romfs_);
            const auto name = Asset::name(asset.model);
            auto scene = reactions_->decode(name, asset.item_id, asset.body_digest);
            std::ostringstream trace;
            if (name == reaction_particles::sprite_model) {
                trace << "live reaction sprite decoded effect=" << std::hex << asset.item_id
                      << " texture=" << asset.body_digest;
            } else {
                trace << "live reaction particle decoded " << name << " material=" << asset.item_id;
            }
            trace << " in C++\n";
            std::cout << trace.str() << std::flush;
            return scene;
        }
        throw std::invalid_argument("unknown live asset kind");
    }

    struct StagedResult {
        Result result;
        bool textures_ready{}, textures_filtered{};
        uint64_t geometry_ticket{};
        bool geometry_ready{};
    };
    struct StageSlot {
        LiveTextureLane lane;
        std::optional<StagedResult> asset;
    };

    static size_t geometry_upload_bytes(const Scene& scene) {
        size_t bytes = 0;
        for (const auto& mesh : scene.meshes) bytes += live_mesh_upload_bytes(mesh);
        return bytes;
    }

    static bool can_stage(const Result& result) {
        return !result.staging_failed && result.scene && !result.scene->meshes.empty();
    }

    std::optional<Result> select_upload(bool visible_only, std::optional<size_t> budget,
                                        OffscreenRenderer& renderer, LiveTextureStaging& staging) {
        std::lock_guard lock(mutex_);
        if (budget) {
            resume_prefetch(*budget);
            const auto deferred = std::erase_if(ready_, [&](const Result& result) {
                const auto bytes = upload_bytes(result);
                if (bytes <= *budget || can_stage(result)) return false;
                budget_deferred_.emplace_back(replay_request(result), bytes);
                return true;
            });
            if (deferred) changed_.notify_all();
        }
        const auto speculative = [&](const StageSlot& slot) {
            return slot.asset && !required_result(slot.asset->result);
        };
        auto slot = std::ranges::find_if(stages_, [](const StageSlot& candidate) { return !candidate.asset; });
        if (visible_only && slot == stages_.end()) slot = std::ranges::find_if(stages_, speculative);
        if (!visible_only && std::ranges::any_of(stages_, speculative)) slot = stages_.end();
        auto next = ready_.end();
        for (auto item = ready_.begin(); item != ready_.end(); ++item) {
            if (visible_only && !(budget ? required_result(*item) : transition_ready(*item))) continue;
            if (budget && slot == stages_.end() && upload_bytes(*item) > *budget) continue;
            if (next == ready_.end() || upload_priority(*item) > upload_priority(*next)) next = item;
        }
        if (next == ready_.end()) return std::nullopt;

        std::optional<Result> result;
        if (budget && upload_bytes(*next) > *budget) {
            StagedResult selected{std::move(*next)};
            if (slot->asset) {
                renderer.discard_staged_asset_geometry(slot->asset->geometry_ticket);
                staging.release(slot->lane);
                *next = std::move(slot->asset->result);
            } else {
                ready_.erase(next);
            }
            slot->asset.emplace(std::move(selected));
        } else {
            result.emplace(std::move(*next));
            ready_.erase(next);
        }
        changed_.notify_all();
        return result;
    }

    bool commit_staged(StageSlot& slot, OffscreenRenderer& renderer, std::vector<MeshUse>& meshes, size_t budget,
                       LiveTextureStaging& staging) {
        auto result = std::move(slot.asset->result);
        const auto geometry = slot.asset->geometry_ticket;
        const auto ready_geometry = slot.asset->geometry_ready ? geometry : 0;
        if (!ready_geometry) renderer.discard_staged_asset_geometry(geometry);
        slot.asset.reset();
        std::cout << "live object staged commit attempt id=" << result.index
                  << " model=" << asset_channel::Asset::name(result.asset.model) << std::endl;
        try {
            const bool consumed = commit_result(renderer, meshes, std::move(result), budget, false, ready_geometry);
            renderer.discard_staged_asset_geometry(ready_geometry);
            staging.release(slot.lane);
            return consumed;
        } catch (...) {
            renderer.discard_staged_asset_geometry(ready_geometry);
            staging.release(slot.lane);
            throw;
        }
    }

    bool poll_staged(StageSlot& slot, OffscreenRenderer& renderer, std::vector<MeshUse>& meshes, size_t budget,
                     LiveTextureStaging& staging) {
        auto& [result, textures_ready, textures_filtered, geometry_ticket, geometry_ready] = *slot.asset;
        if (!staging.owns(slot.lane)) textures_ready = false;
        auto& scene = *result.scene;
        if (!textures_filtered) {
            remove_unsupported_block_textures(renderer, scene, result.texture_digests);
            textures_filtered = true;
        }
        if (scene.meshes.empty()) return commit_staged(slot, renderer, meshes, budget, staging);
        try {
            if (!textures_ready && !scene.textures.empty()) {
                const auto slice = staging.advance(slot.lane, scene.textures, result.texture_digests, budget);
                textures_ready = slice.ready;
                if (slice.submitted_bytes) {
                    std::cout << "live object staging id=" << result.index << " bytes=" << slice.submitted_bytes
                              << " budget=" << budget << " ready=" << slice.ready << std::endl;
                    return true;
                }
            }
            if (!scene.textures.empty() && !textures_ready) return false;
            if (!geometry_ready && (geometry_ticket || geometry_upload_bytes(scene) > budget)) {
                const auto slice = renderer.stage_asset_geometry(scene.meshes, geometry_ticket, budget);
                geometry_ticket = slice.ticket;
                geometry_ready = slice.ready;
                if (slice.copied_bytes) {
                    std::cout << "live object geometry staging id=" << result.index << " bytes=" << slice.copied_bytes
                              << " budget=" << budget << " ready=" << slice.ready << std::endl;
                    return true;
                }
                if (!geometry_ready) return false;
            }
        } catch (const std::length_error& error) {
            fail_staged(slot, renderer, staging, error);
            return false;
        } catch (const std::invalid_argument& error) {
            fail_staged(slot, renderer, staging, error);
            return false;
        } catch (...) {
            renderer.discard_staged_asset_geometry(geometry_ticket);
            staging.release(slot.lane);
            slot.asset.reset();
            throw;
        }
        return commit_staged(slot, renderer, meshes, budget, staging);
    }

    void fail_staged(StageSlot& slot, OffscreenRenderer& renderer, LiveTextureStaging& staging, const std::exception& error) {
        auto& result = slot.asset->result;
        result.staging_failed = true;
        std::cerr << "live object staging unavailable " << asset_channel::Asset::name(result.asset.model)
                  << " " << error.what() << std::endl;
        renderer.discard_staged_asset_geometry(slot.asset->geometry_ticket);
        staging.release(slot.lane);
        {
            std::lock_guard lock(mutex_);
            budget_deferred_.emplace_back(replay_request(result), upload_bytes(result));
        }
        slot.asset.reset();
    }

    bool commit_result(OffscreenRenderer& renderer, std::vector<MeshUse>& meshes, Result result,
                       size_t max_background_bytes, bool visible_only = false, uint64_t geometry_ticket = 0) {
        const auto kind = result.asset.kind;
        if (kind == asset_channel::Kind::animated_texture) {
            entries_[result.index].range.finished = true;
            if (result.animated_texture) {
                animated_uploads_.push_back(std::move(result));
                upload_animated_view(renderer, meshes, max_background_bytes, visible_only);
            }
            return true;
        }
        if (!result.warm) {
            entries_[result.index].range.finished = true;
            if (reuse_expression(result.index, result.asset)) return true;
        } else if (kind == asset_channel::Kind::face ? prepared_faces_.contains(face_key(result.asset)) :
                   prepared_actor_expressions_.contains(actor_expression_key(result.asset))) {
            return true;
        }
        if (!result.scene) return true;
        uint32_t first = 0;
        try {
            remove_unsupported_block_textures(renderer, *result.scene, result.texture_digests);
            if (result.scene->meshes.empty()) return true;
            first = renderer.register_asset(*result.scene, result.texture_digests, geometry_ticket);
        } catch (const std::length_error& error) {
            std::cerr << "live asset unavailable " << asset_channel::Asset::name(result.asset.model)
                      << " " << error.what() << std::endl;
            return true;
        }
        if (first != meshes.size()) throw std::logic_error("live furniture mesh IDs are misaligned");
        const auto uses = mesh_uses(result.scene->meshes);
        meshes.insert(meshes.end(), uses.begin(), uses.end());
        if (kind == asset_channel::Kind::face) prepared_faces_.emplace(face_key(result.asset), first);
        if (face_trace_ && kind == asset_channel::Kind::face && result.scene->meshes.front().resident_face)
            std::cout << "live face signed material " << asset_channel::Asset::name(result.asset.model)
                      << " archive=" << asset_channel::Asset::name(result.asset.body)
                      << " normal=" << asset_channel::Asset::name(result.asset.fabric) << '\n';
        Range range{first, static_cast<uint32_t>(uses.size()), std::move(result.pose),
                    kind == asset_channel::Kind::face || kind == asset_channel::Kind::socks ||
                    kind == asset_channel::Kind::resident_skin ||
                    (kind == asset_channel::Kind::resident_detail && result.asset.bone_count == 30), true};
        if (kind == asset_channel::Kind::villager && result.asset.body_digest)
            prepared_actor_expressions_.try_emplace(actor_expression_key(result.asset), range);
        if (result.warm) {
            if (face_trace_) {
                if (kind == asset_channel::Kind::face)
                    std::cout << "live face warmed " << asset_channel::Asset::name(result.asset.model)
                              << " archive=" << asset_channel::Asset::name(result.asset.body) << '\n';
                else
                    std::cout << "live actor expression warmed " << asset_channel::Asset::name(result.asset.model)
                              << " shape=" << result.asset.item_id << " variant=" << result.asset.body_digest << '\n';
            }
            return true;
        }
        range.aquarium = kind == asset_channel::Kind::furniture &&
            asset_channel::Asset::name(result.asset.model).starts_with("FtrFish");
        entries_[result.index].range = std::move(range);
        std::cout << "live asset uploaded " << asset_channel::Asset::name(result.asset.model)
                  << " id=" << result.index << " meshes=" << uses.size() << std::endl;
        return true;
    }

    bool required_result(const Result& result) const {
        return !result.warm && view_demand_.required(result.index);
    }

    bool transition_ready(const Result& result) const {
        // A finished worker result can arrive after this view was classified by origin.
        return required_result(result) && (!result.has_upload_bounds || entries_[result.index].rigid_bounds.has_value());
    }

    int upload_priority(const Result& result) const {
        return result.warm ? 0 : 1 + view_demand_.priority(result.index);
    }

    static uint64_t upload_bytes(const Result& result) {
        if (result.animated_texture) return texture_storage_bytes(*result.animated_texture) + 15;
        return result.scene ? live_scene_upload_bytes(*result.scene) : 0;
    }

    // These decoders use immutable archive reads and write only to their own result.
    static bool room_decode(const Result& result) {
        using asset_channel::Kind;
        return result.asset.kind == Kind::room_surface || result.asset.kind == Kind::room_environment ||
               result.asset.kind == Kind::furniture;
    }

    enum class DecodeLane { main, room };

    auto required_pending(std::deque<Result>& queue, DecodeLane lane) {
        return std::ranges::find_if(queue, [&](const auto& result) {
            return required_result(result) && (lane == DecodeLane::main || room_decode(result));
        });
    }

    auto speculative_ready() {
        return std::ranges::find_if(ready_, [&](const auto& result) { return !required_result(result); });
    }

    static Result replay_request(const Result& completed) {
        return {.index = completed.index, .asset = completed.asset, .warm = completed.warm,
                .staging_failed = completed.staging_failed};
    }

    void retry(Result request) {
        auto& queue = !request.warm ? queue_ :
            request.asset.kind == asset_channel::Kind::face ? face_warm_queue_ : actor_warm_queue_;
        queue.push_front(std::move(request));
    }

    void defer_ready(std::deque<Result>::iterator completed) {
        retry(replay_request(*completed));
        ready_.erase(completed);
    }

    void resume_prefetch(size_t budget) {
        const bool resumed = std::erase_if(budget_deferred_, [&](auto& item) {
            const bool required = loading_ && required_result(item.first);
            if (!required && (!budget || item.second > budget)) return false;
            retry(std::move(item.first));
            return true;
        }) != 0;
        if (resumed) changed_.notify_all();
    }

    void decode(std::stop_token stop, DecodeLane lane) {
        const bool main = lane == DecodeLane::main;
        std::error_code error;
        if (main && !stop.stop_requested() &&
            std::filesystem::is_regular_file(romfs_ / "Effect/Park_Static.Nin_NX_NVN.szs", error)) {
            try {
                reactions_.emplace(romfs_);
            } catch (const std::exception& problem) {
                std::cerr << "live reaction archive " << problem.what() << std::endl;
            }
        }
        constexpr size_t decode_slots = 2;
        const auto required_work = [&] {
            return required_pending(scene_queue_, lane) != scene_queue_.end() ||
                   required_pending(queue_, lane) != queue_.end();
        };
        while (!stop.stop_requested()) {
            Result result;
            std::optional<RoomArchiveCue> preload;
            uint64_t room_source = 0;
            {
                std::unique_lock lock(mutex_);
                if (!changed_.wait(lock, stop, [&] {
                        if (!main && !loading_) return false;
                        const bool has_required = required_work();
                        if (main && loading_ && !has_required && !room_preloads_.empty()) return true;
                        if (ready_.size() + decoding_ >= decode_slots)
                            return has_required && speculative_ready() != ready_.end();
                        return has_required || (main && !loading_ && (!scene_queue_.empty() || !queue_.empty() ||
                            !face_warm_queue_.empty() || !actor_warm_queue_.empty()));
                    })) return;
                if (loading_ && !required_work()) {
                    preload = std::move(room_preloads_.front());
                    room_preloads_.pop_front();
                } else {
                    // Reserve capacity until the worker publishes its result. A newly required
                    // request can replace completed speculative work while both workers run.
                    if (ready_.size() + decoding_ >= decode_slots) defer_ready(speculative_ready());
                    ++decoding_;
                    if (loading_) {
                        auto* pending = &scene_queue_;
                        auto required = required_pending(*pending, lane);
                        if (required == pending->end()) {
                            pending = &queue_;
                            required = required_pending(*pending, lane);
                        }
                        result = std::move(*required);
                        pending->erase(required);
                        if (room_decode_trace_ && room_decode(result)) room_source = view_source_;
                    } else if (auto requested = view_demand_.take(scene_queue_, queue_)) {
                        result = std::move(*requested);
                    } else {
                        auto& pending = !scene_queue_.empty() ? scene_queue_ : !face_warm_queue_.empty() ? face_warm_queue_ :
                            !actor_warm_queue_.empty() ? actor_warm_queue_ : queue_;
                        result = std::move(pending.front());
                        pending.pop_front();
                    }
                }
            }
            if (preload) {
                try {
                    if (const auto bytes = archives_.preload(preload->name, preload->source))
                        std::osyncstream(std::cout) << "live room archive preloaded " << preload->name
                            << " opened_source=" << preload->source << " bytes=" << bytes << '\n';
                } catch (const std::exception& error) {
                    std::cerr << "live room archive preload unavailable " << preload->name << ' ' << error.what() << '\n';
                }
                continue;
            }
            using Clock = std::chrono::steady_clock;
            const auto started = room_source ? Clock::now() : Clock::time_point{};
            try {
                if (result.asset.kind == asset_channel::Kind::animated_texture) {
                    const auto name = asset_channel::Asset::name(result.asset.model);
                    result.animated_texture = open_archive(name).animated_texture(name, result.asset.animated_binding());
                } else {
                    auto scene = fetch(result);
                    result.texture_digests = digest_streamed_textures(scene.textures);
                    result.scene.emplace(std::move(scene));
                }
            } catch (const std::exception& error) {
                std::cerr << "live asset unavailable " << asset_channel::Asset::name(result.asset.model)
                          << " " << error.what() << std::endl;
            }
            // Attachment poses can replace the source placement transform during resolve.
            const auto bounds = !result.warm && !result.pose && result.scene
                ? rigid_upload_bounds(result.scene->meshes) : std::nullopt;
            if (room_source) {
                using namespace std::chrono;
                std::osyncstream(std::cout) << "live room decode job source=" << room_source
                    << " id=" << result.index << " model=" << asset_channel::Asset::name(result.asset.model)
                    << " worker=" << (main ? "main" : "room")
                    << " start_ns=" << duration_cast<nanoseconds>(started.time_since_epoch()).count()
                    << " elapsed_ns=" << duration_cast<nanoseconds>(Clock::now() - started).count() << '\n';
            }
            {
                std::lock_guard lock(mutex_);
                if (bounds) decoded_bounds_.emplace_back(result.index, *bounds);
                result.has_upload_bounds = bounds.has_value();
                ready_.push_back(std::move(result));
                --decoding_;
                if (view_ready_ && loading_ && required_result(ready_.back())) SetEvent(view_ready_);
            }
            changed_.notify_all();
        }
    }

    asset_channel::Registry registry_;
    asset_channel::Registry room_archives_;
    uint32_t next_room_archive_{};
    std::wstring channel_;
    std::filesystem::path romfs_;
    GameArchiveCache& archives_;
    const bool park_surfaces_;
    const bool greenhouse_grass_preview_ = park_surfaces_ && [] {
        const auto* value = std::getenv("NX_NATIVE_SCENE_GREENHOUSE_GRASS_PREVIEW");
        return value && std::string_view(value) == "1";
    }();
    const bool actor_block_albedo_, field_block_albedo_;
    const HANDLE view_ready_;
    std::optional<GameItemResources> item_resources_;
    std::optional<GameMuseumExhibits> museum_exhibits_;
    std::optional<GameRoadResources> roads_;
    std::map<uint64_t, std::string> television_programs_;
    std::optional<GameReactionArchive> reactions_;
    uint32_t watering_spray_{missing_asset}, watering_damp_{missing_asset}, net_dust_{missing_asset},
             ignition_flame_{missing_asset};
    std::array<uint32_t, shovel_contact::effects.size() + shovel_opening::materials.size()> shovel_dust_ = [] {
        std::array<uint32_t, shovel_contact::effects.size() + shovel_opening::materials.size()> ids;
        ids.fill(missing_asset);
        return ids;
    }();
    std::array<uint32_t, field_bursts::profiles.size()> movement_dust_ = [] {
        std::array<uint32_t, field_bursts::profiles.size()> ids;
        ids.fill(missing_asset);
        return ids;
    }();
    std::mutex mutex_;
    std::condition_variable_any changed_;
    size_t decoding_{};
    std::deque<RoomArchiveCue> room_preloads_;
    std::deque<Result> scene_queue_, queue_, ready_;
    std::deque<Result> face_warm_queue_, actor_warm_queue_;
    std::deque<Result> animated_uploads_;
    std::vector<std::pair<uint32_t, rigid_bounds::Bounds>> decoded_bounds_;
    std::deque<std::pair<Result, uint64_t>> budget_deferred_;
    std::array<StageSlot, 2> stages_{{{LiveTextureLane::objects}, {LiveTextureLane::speculative_objects}}};
    std::set<std::tuple<std::string, uint32_t, bool>> expression_families_;
    size_t warm_scheduled_{};
    std::map<FaceKey, uint32_t> prepared_faces_;
    std::set<ActorSectionKey> actor_expression_families_;
    size_t actor_warm_scheduled_{};
    std::map<ActorExpressionKey, Range> prepared_actor_expressions_;
    const bool face_trace_ = std::getenv("NX_NATIVE_SCENE_FACE_TRACE") != nullptr;
    const bool fishing_line_trace_ = std::getenv("NX_NATIVE_SCENE_FISHING_LINE_TRACE") != nullptr;
    const bool animated_trace_ = std::getenv("NX_NATIVE_SCENE_ANIMATED_TEXTURE_TRACE") != nullptr;
    const bool room_decode_trace_ = std::getenv("NX_NATIVE_SCENE_ROOM_DECODE_TRACE") != nullptr;
    LiveAssetViewDemand view_demand_;
    uint64_t view_source_{};
    bool loading_{true};
    std::vector<std::string> outfit_archives_;
    std::vector<Entry> entries_;
    std::map<ActorSectionKey, uint32_t> villager_sections_;
    std::map<std::tuple<std::array<char, 64>, std::array<char, 64>, uint64_t, uint32_t>, uint32_t> televisions_;
    ResidentParts previous_resident_ = empty_resident;
    ResidentParts preview_resident_ = empty_resident;
    uint64_t last_animated_frame_{};
    std::vector<PlacedAnimatedView> previous_animated_views_, animated_views_;
    std::vector<NativeSceneLiveInstance> instances_;
    std::vector<uint32_t> palettes_;
    std::vector<float> foliage_;
    std::vector<SurfaceEmissionMotion> surface_emission_motion_;
    std::vector<ParticleMaterialMotion> particle_material_motion_;
    std::jthread worker_;
    std::jthread room_worker_;
};

}  // namespace native_scene
