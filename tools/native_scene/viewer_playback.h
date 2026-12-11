#pragma once

#include "frame_stream.h"
#include "live_probe/frame_input.h"

#include <cmath>
#include <string>

namespace native_scene {

inline bool near_view(const std::array<float, 16>& camera, const NativeSceneLiveInstance& instance) {
    const auto project = [&](size_t row) {
        const auto* plane = camera.data() + 4 * row;
        return plane[0] * instance.model[3] + plane[1] * instance.model[7] +
               plane[2] * instance.model[11] + plane[3];
    };
    const float w = project(3);
    // The origin stands in for bounds until the mesh has been decoded.
    return w > 0 && std::abs(project(0)) <= 1.25f * w && std::abs(project(1)) <= 1.25f * w &&
           project(2) >= -.25f * w && project(2) <= 1.25f * w;
}

inline void copy_viewer_frame(RenderFrameInput& input, const TypedSceneFrame& frame,
                              std::span<const MeshUse> meshes, std::size_t texture_count) {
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
    input.id = frame.id;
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
