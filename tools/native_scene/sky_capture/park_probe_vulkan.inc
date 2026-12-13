// Included from render.cpp after OffscreenRenderer::Impl is defined.

void OffscreenRenderer::Impl::record_park_probe(const std::optional<SkyAtmosphereDraw>& sky,
                                               const std::optional<ParkProbeSkyState>& probe,
                                               uint64_t source_frame, RenderReport& report) {
    if (!options_.reflection_probe) return;
    if (!source_frame || !sky || !probe) {
        probe_last_frame_.reset();
        probe_next_face_ = 0;
        return;
    }
    if (probe_last_frame_ == source_frame) return;
    if (!probe_last_frame_ || source_frame - 1 != *probe_last_frame_) probe_next_face_ = 0;
    probe_last_frame_ = source_frame;

    const auto face = make_park_probe_atmosphere_face(probe_next_face_ % park_probe_face_count, sky->parameters, probe);
    if (!face) {
        probe_next_face_ = 0;
        return;
    }
    if (!probe_cube_) {
        const VkDescriptorImageInfo scatter{sky_sampler_, sky_atlas_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        probe_cube_ = std::make_unique<ParkProbeCube>(physical_, device_, scatter,
                                                     sky_atmosphere_vert_spv, park_probe_atmosphere_frag_spv);
        probe_atlas_ = std::make_unique<ParkProbeAtlas>(device_, physical_, probe_cube_->sampled_cube());
    }
    if (probe_next_face_ < park_probe_face_count) {
        probe_cube_->record_face(commands_, probe_next_face_, face->draw);
        report.reflection_cube_face = probe_next_face_++;
        return;
    }

    // Each complete cycle replaces the older slot. An interrupted cube never
    // reaches the atlas stage, so material consumers can retain the last result.
    const auto slot = probe_next_atlas_;
    probe_atlas_->record(commands_, slot, probe_atlas_initialized_[slot],
                         VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
    probe_atlas_initialized_[slot] = true;
    probe_next_atlas_ = 1 - slot;
    probe_next_face_ = 0;
    report.reflection_atlas_updated = true;
}
