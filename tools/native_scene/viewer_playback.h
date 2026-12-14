#pragma once

#include "frame_stream.h"
#include "live_probe/frame_input.h"
#include "rigid_bounds.h"
#include "world_deformation.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <set>
#include <string>
#include <utility>

namespace native_scene {

// Estimate the next outdoor view from the translation in the game camera.
// A cut, a projection change, or a gap in source samples starts a new estimate.
class LiveUploadLookahead {
public:
    using Camera = std::array<float, 16>;

    std::optional<Camera> observe(uint64_t source, const Camera& camera, bool outdoor) {
        if (!outdoor) {
            reset();
            return {};
        }
        if (previous_ && previous_->source == source && previous_->camera == camera) return predicted_;
        const auto before = std::exchange(previous_, Sample{source, camera});
        predicted_.reset();
        if (!before || source <= before->source || source - before->source > 4) return {};
        const double elapsed = double(source - before->source);
        Camera predicted = camera;
        bool translated = false;
        for (size_t row = 0; row < 4; ++row) {
            const size_t at = row * 4;
            const double norm = std::hypot(camera[at], camera[at + 1], camera[at + 2]);
            if (!std::isfinite(norm)) return {};
            for (size_t col = 0; col < 3; ++col) {
                if (std::abs(double(camera[at + col]) - before->camera[at + col]) > norm * .002)
                    return {};
            }
            const double velocity = (double(camera[at + 3]) - before->camera[at + 3]) / elapsed;
            // The bound is in world units per game tick. It rejects loading cuts.
            if (!std::isfinite(velocity) || std::abs(velocity) > norm * 12.0) return {};
            translated |= std::abs(velocity) > norm * .05;
            predicted[at + 3] = float(camera[at + 3] + velocity * 10.0);
            if (!std::isfinite(predicted[at + 3])) return {};
        }
        if (translated) predicted_ = predicted;
        return predicted_;
    }

    void reset() {
        previous_.reset();
        predicted_.reset();
    }

private:
    struct Sample {
        uint64_t source;
        Camera camera;
    };
    std::optional<Sample> previous_;
    std::optional<Camera> predicted_;
};

class LiveUploadView {
public:
    explicit LiveUploadView(const TypedSceneFrame& frame) : LiveUploadView(frame, frame.camera) {}

    LiveUploadView(const TypedSceneFrame& frame, const LiveUploadLookahead::Camera& camera)
        : camera_(camera), planes_(rigid_bounds::clip_planes(camera)), drum_(frame.deformation) {
        if (drum_ && rigid_bounds::deformation_affects_bounds(drum_->wave, drum_->drum))
            deformation_ = rigid_bounds::prepare_deformation_bounds(drum_->wave, drum_->drum);
    }

    bool contains(const NativeSceneLiveInstance& instance, const std::optional<rigid_bounds::Bounds>& bounds) const {
        if (bounds) {
            const auto hit = rigid_bounds::intersects_rigid_bounds(*bounds, instance.model, planes_,
                deformation_ ? &*deformation_ : nullptr);
            if (hit) return *hit;
        }
        // The deformed origin stands in for bounds until the mesh has been decoded.
        std::array<double, 3> origin{instance.model[3], instance.model[7], instance.model[11]};
        if (drum_) origin = deform_world_point(origin, drum_->wave, drum_->drum);
        const auto project = [&](size_t row) {
            const auto* plane = camera_.data() + 4 * row;
            return plane[0] * origin[0] + plane[1] * origin[1] + plane[2] * origin[2] + plane[3];
        };
        const double w = project(3);
        return w > 0 && std::abs(project(0)) <= 1.25 * w && std::abs(project(1)) <= 1.25 * w &&
               project(2) >= -.25 * w && project(2) <= 1.25 * w;
    }

private:
    LiveUploadLookahead::Camera camera_;
    std::array<rigid_bounds::ClipPlane, 6> planes_;
    std::optional<NativeSceneLiveDrum> drum_;
    std::optional<rigid_bounds::DeformationBounds> deformation_;
};

inline std::optional<rigid_bounds::Bounds> rigid_upload_bounds(std::span<const Mesh> meshes) {
    std::optional<rigid_bounds::Bounds> result;
    for (const auto& mesh : meshes) {
        if (mesh.directional_shadow_only || mesh.water_mask) continue;
        // These vertex paths can change the position or clip depth independently of the affine model.
        if (mesh.joint_count || (mesh.soft_depth && (mesh.soft_depth->wisp_flame || mesh.soft_depth->oops_star_depth_bias)))
            return {};
        const auto section = rigid_bounds::local_bounds(mesh.positions);
        if (!section) continue;
        if (!result) {
            result = section;
            continue;
        }
        for (size_t axis = 0; axis < 3; ++axis) {
            result->lo[axis] = std::min(result->lo[axis], section->lo[axis]);
            result->hi[axis] = std::max(result->hi[axis], section->hi[axis]);
        }
    }
    return result;
}

struct LiveRoomIdentity {
    std::array<char, 64> model{};
    bool operator==(const LiveRoomIdentity&) const = default;
};

struct LiveSceneView {
    bool indoors{};
    std::optional<LiveRoomIdentity> room;
};

struct LiveFirstViewDecision {
    bool hold{}, started_wait{}, finished_wait{}, superseded{};
};

enum class LiveUploadScope : uint8_t { required, visible, background };

inline size_t live_mesh_upload_bytes(const Mesh& mesh) {
    // Leave room for packed normals, tangents, skinning and transfer padding.
    return mesh.positions.size() * 128 + mesh.indices.size() * sizeof(uint32_t);
}

inline size_t live_scene_upload_bytes(const Scene& scene) {
    size_t bytes = 0;
    for (const auto& mesh : scene.meshes) bytes += live_mesh_upload_bytes(mesh);
    for (const auto& texture : scene.textures) bytes += texture_storage_bytes(texture);
    return bytes;
}

enum class LiveBackgroundWork : uint8_t { idle, transfer, reflection };

class LiveBackgroundUploads {
public:
    static constexpr size_t max_bytes = 4 * 1024 * 1024;

    void presented(uint64_t received) {
        received_ = received;
        used_ = false;
        estimated_ns_ = minimum_ns + (estimated_ns_ - minimum_ns) * 7 / 8;
        reflection_ns_ = minimum_reflection_ns + (reflection_ns_ - minimum_reflection_ns) * 7 / 8;
    }

    void pause() { used_ = true; }

    size_t allowance(uint64_t now) const {
        const auto remaining = remaining_ns(now);
        if (remaining < estimated_ns_) return 0;
        return static_cast<size_t>(std::min<uint64_t>(max_bytes, remaining * bytes_per_ms / 1'000'000));
    }

    bool can_update_reflection(uint64_t now) const { return remaining_ns(now) >= reflection_ns_; }

    void uploaded(uint64_t start, uint64_t end) {
        used_ = true;
        estimated_ns_ = std::max(estimated_ns_, end - start);
    }

    template<class Clock, class Upload>
    void poll(size_t lane_count, uint64_t start, Clock now, Upload upload) {
        for (const auto scope : {LiveUploadScope::visible, LiveUploadScope::background}) {
            for (size_t offset = 0; offset < lane_count; ++offset) {
                const auto attempt = now();
                const auto bytes = allowance(attempt);
                if (!bytes && !can_update_reflection(attempt)) return;
                const auto lane = (next_lane_ + offset) % lane_count;
                const auto work = upload(lane, scope, bytes);
                if (work == LiveBackgroundWork::idle) continue;
                if (work == LiveBackgroundWork::reflection) {
                    // Probe rendering shares the frame allowance but has an independent cost estimate.
                    reflection_ns_ = std::max(reflection_ns_, now() - attempt);
                    used_ = true;
                } else {
                    uploaded(start, now());
                }
                next_lane_ = (lane + 1) % lane_count;
                return;
            }
        }
    }

private:
    uint64_t remaining_ns(uint64_t now) const {
        if (used_ || now < received_ || now - received_ >= frame_window_ns) return 0;
        return frame_window_ns - (now - received_);
    }

    // A local estimate for a 30 Hz feed. Reserve time for source-to-viewer
    // delivery and the next frame. An archive upload is synchronous once begun.
    static constexpr uint64_t frame_window_ns = 33'333'334 - 8'000'000;
    static constexpr uint64_t minimum_ns = 2'000'000;
    static constexpr uint64_t minimum_reflection_ns = 5'000'000;
    static constexpr uint64_t bytes_per_ms = 256 * 1024;
    uint64_t received_{}, estimated_ns_{minimum_ns}, reflection_ns_{minimum_reflection_ns};
    size_t next_lane_{};
    bool used_{true};
};

class LiveFirstViewGate {
public:
    bool note_loading(uint64_t source) {
        if (source <= latest_loading_ || source <= last_revealed_source_) return false;
        latest_loading_ = source;
        preparing_ = true;
        return true;
    }

    void require_preparation() { preparing_ = true; }

    bool needs_readiness(const LiveSceneView& scene) const {
        return preparing_ || (revealed_ && (revealed_->indoors != scene.indoors ||
                                            (scene.room && revealed_->room != scene.room)));
    }

    bool source_is_superseded(uint64_t source) const { return source < latest_loading_; }

    LiveFirstViewDecision evaluate(uint64_t source, const LiveSceneView& scene, size_t required_assets) {
        preparing_ = needs_readiness(scene);
        const bool superseded = source_is_superseded(source);
        if (preparing_ && (superseded || required_assets)) {
            const bool started = !waiting_;
            waiting_ = true;
            return {.hold = true, .started_wait = started, .superseded = superseded};
        }
        const bool finished = waiting_;
        preparing_ = waiting_ = false;
        last_revealed_source_ = source;
        // An indoor view can omit the root during camera cuts. Keep its last concrete identity.
        if (!revealed_ || revealed_->indoors != scene.indoors || scene.room) revealed_ = scene;
        return {.finished_wait = finished};
    }

private:
    std::optional<LiveSceneView> revealed_;
    uint64_t latest_loading_{}, last_revealed_source_{};
    bool preparing_{true}, waiting_{};
};

enum class LiveAssetReadiness : uint8_t { unavailable, pending, ready };

class LiveAssetViewDemand {
public:
    void add(uint32_t id, bool required) {
        if (required) required_.insert(id);
        else referenced_.insert(id);
    }

    // A compatible authored section is enough to reveal the view. Its exact
    // expression can change while the substitute is being loaded.
    void require_variant(uint32_t exact, bool exact_pending, uint32_t substitute, LiveAssetReadiness substitute_state) {
        if (substitute_state == LiveAssetReadiness::pending) add(substitute, true);
        if (exact_pending) add(exact, substitute_state == LiveAssetReadiness::unavailable);
    }

    void prefer(uint32_t id) { preferred_.insert(id); }

    bool required(uint32_t id) const { return required_.contains(id); }
    size_t required_count() const { return required_.size(); }

    int priority(uint32_t id) const {
        if (required(id)) return 3;
        if (preferred_.contains(id)) return 2;
        return referenced_.contains(id) ? 1 : 0;
    }

    template<class Queue>
    auto next_ready(Queue& completed) const {
        return std::ranges::max_element(completed, {}, [&](const auto& item) {
            return item.warm ? 0 : 1 + priority(item.index);
        });
    }

    template<class Queue>
    std::optional<typename Queue::value_type> take(Queue& scene, Queue& other) const {
        for (const auto* wanted : {&required_, &preferred_, &referenced_}) {
            if (wanted->empty()) continue;
            for (auto* queue : {&scene, &other}) {
                const auto request = std::ranges::find_if(*queue, [&](const auto& item) { return wanted->contains(item.index); });
                if (request == queue->end()) continue;
                auto result = std::move(*request);
                queue->erase(request);
                return std::optional{std::move(result)};
            }
        }
        return std::nullopt;
    }

private:
    std::set<uint32_t> required_, preferred_, referenced_;
};

// Consume records in the same forward order as instance compaction or expansion.
template<class Record>
class InstanceMotionCursor {
public:
    explicit InstanceMotionCursor(std::span<const Record> records) : remaining_(records) {}

    std::span<const Record> take(size_t instance) {
        while (!remaining_.empty() && remaining_.front().instance < instance) remaining_ = remaining_.subspan(1);
        size_t count = 0;
        while (count < remaining_.size() && remaining_[count].instance == instance) ++count;
        const auto records = remaining_.first(count);
        remaining_ = remaining_.subspan(count);
        return records;
    }

    size_t compact(std::span<Record> output, size_t source, uint32_t target) {
        const auto records = take(source);
        for (size_t i = 0; i < records.size(); ++i) {
            auto record = records[i];
            record.instance = target;
            output[i] = record;
        }
        return records.size();
    }

private:
    std::span<const Record> remaining_;
};

inline void place_surface_emission_motion(std::vector<SurfaceEmissionMotion>& output,
                                         std::span<const SurfaceEmissionMotion> candidates,
                                         const MeshUse& mesh, uint32_t instance) {
    const auto match = std::ranges::find(candidates, mesh.surface_emission_shape, &SurfaceEmissionMotion::shape);
    if (match != candidates.end()) {
        auto record = *match;
        record.instance = instance;
        output.push_back(record);
    }
}

template<class Record>
inline void replace_instance_motion(std::vector<Record>& records, size_t instance, size_t replacements) {
    std::erase_if(records, [=](const auto& record) { return record.instance == instance; });
    for (auto& record : records)
        if (record.instance > instance) record.instance = static_cast<uint32_t>(record.instance - 1 + replacements);
}

inline bool covers_viewport_with_opaque_texture(const NativeSceneLiveSprite& sprite) {
    constexpr std::array<float, 4> viewport{0, 0, 1, 1};
    return sprite.rgba[3] == 1.f && std::ranges::equal(sprite.rect, viewport) &&
           std::ranges::all_of(sprite.uv, [](float coordinate) { return coordinate >= 0.f && coordinate <= 1.f; });
}

inline void copy_viewer_frame(RenderFrameInput& input, const TypedSceneFrame& frame,
                              std::span<const MeshUse> meshes, std::size_t texture_count) {
    input.menu_preview.reset();
    if (frame.menu_preview && !frame.menu_preview->instances.empty()) {
        const auto& preview = *frame.menu_preview;
        const NativeSceneLivePose preview_pose{preview.palette_offsets.data(), preview.bone_palette.data(),
                                               static_cast<uint32_t>(preview.bone_palette.size())};
        const NativeSceneLiveFrameInput preview_parameters{nullptr, &preview_pose, nullptr};
        RenderFrameInput model;
        if (!copy_frame_data(model, preview.camera.data(), preview.instances.data(),
                             static_cast<uint32_t>(preview.instances.size()), meshes, &preview_parameters))
            throw std::invalid_argument("invalid menu preview model inputs for stream frame " + std::to_string(frame.id));
        input.menu_preview = RenderMenuPreview{model.camera, std::move(model.instances), std::move(model.bone_palette)};
    }
    if (frame.hud_only) {
        if (!input.world_id || !copy_sprites(input.sprites, frame.sprites.data(),
                                             static_cast<uint32_t>(frame.sprites.size()), texture_count))
            throw std::invalid_argument("invalid HUD-only inputs for stream frame " + std::to_string(frame.id));
        input.id = frame.id;
        return;
    }
    const NativeSceneLivePose pose{frame.palette_offsets.data(), frame.bone_palette.data(),
                                   static_cast<uint32_t>(frame.bone_palette.size())};
    const NativeSceneLiveFrameInput parameters{frame.deformation ? &*frame.deformation : nullptr,
                                               frame.palette_offsets.empty() ? nullptr : &pose,
                                               frame.grass ? &*frame.grass : nullptr};
    if (!copy_frame_data(input, frame.camera.data(), frame.instances.data(),
                         static_cast<uint32_t>(frame.instances.size()), meshes, &parameters,
                         frame.foliage_v.empty() ? nullptr : frame.foliage_v.data()) ||
        !copy_sprites(input.sprites, frame.sprites.data(),
                      static_cast<uint32_t>(frame.sprites.size()), texture_count))
        throw std::invalid_argument("invalid renderer inputs for stream frame " + std::to_string(frame.id));
    input.grass_edge.reset();
    if (frame.grass_edge) {
        const auto& edge = *frame.grass_edge;
        const std::array eye{edge.eye[0], edge.eye[1], edge.eye[2]};
        if (!input.grass || edge.texture >= texture_count || !finite_frame_values(eye) || !(edge.ratio >= 0 && edge.ratio <= 1))
            throw std::invalid_argument("invalid grass edge inputs for stream frame " + std::to_string(frame.id));
        input.grass_edge = GrassEdgeParameters{edge.texture, eye, edge.ratio};
    }
    input.lighting = frame.lighting;
    input.indoor_lighting = frame.indoor_lighting;
    input.indoor_surface = frame.indoor_surface;
    input.room_probe = frame.room_probe;
    input.room_shade = frame.room_shade;
    input.room_shadow_camera = frame.room_shadow_camera;
    input.home_room_probe = frame.home_room_probe;
    input.greenhouse_probe = frame.room_probe_scene;
    input.indoor_local_lights = frame.indoor_local_lights;
    input.ocean_waves = frame.ocean_waves;
    input.plant_wind = frame.plant_wind;
    input.field_grass_wind = frame.field_grass_wind;
    input.surface_emission_motion = frame.surface_emission_motion;
    input.particle_material_motion = frame.particle_material_motion;
    input.entrance = frame.entrance;
    input.park_sky = frame.park_sky;
    input.park_clouds = frame.park_clouds;
    input.scene_tone = frame.scene_tone;
    input.moon = frame.moon;
    input.park_probe_sky = frame.park_probe_sky;
    input.park_probe_surface = frame.park_probe_surface;
    input.park_ground_light = frame.park_ground_light;
    input.park_shadow_zone = frame.park_shadow_zone;
    input.waterfall_flow = frame.waterfall_flow;
    input.park_facade_controls = frame.park_facade_controls;
    input.id = frame.id;
    input.world_id = frame.id;
}

// Read and convert at most one new frame per completed present. An acquire or
// present retry uses the same converted input and does not advance the stream.
class ViewerPlayback {
public:
    ViewerPlayback(std::istream& source, std::string_view digest, const Scene& catalog)
        : reader_(source, digest), meshes_(mesh_uses(catalog.meshes)), texture_count_(catalog.textures.size()) {
        const auto& info = reader_.info();
        if (info.width != catalog.width || info.height != catalog.height)
            throw std::invalid_argument("typed scene stream extent differs from the asset catalog");
    }

    uint32_t count() const noexcept { return reader_.info().count; }

    const RenderFrameInput& current() {
        if (pending_) return input_;
        if (!reader_.next(decoded_)) throw std::logic_error("typed scene playback is exhausted");
        copy_viewer_frame(input_, decoded_, meshes_, texture_count_);
        pending_ = true;
        return input_;
    }

    uint64_t presented() {
        if (!pending_) throw std::logic_error("typed scene present has no pending frame");
        pending_ = false;
        return input_.id;
    }

private:
    FrameStreamReader reader_;
    std::vector<MeshUse> meshes_;
    std::size_t texture_count_;
    TypedSceneFrame decoded_{};
    RenderFrameInput input_;
    bool pending_{};
};

}  // namespace native_scene
