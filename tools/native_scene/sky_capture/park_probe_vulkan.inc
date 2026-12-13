// Included from render.cpp after OffscreenRenderer::Impl is defined.

void OffscreenRenderer::Impl::register_park_probe_terrain(ProbeTerrainAsset asset) {
    if (probe_terrain_asset_) throw std::logic_error("reflection terrain is already registered");
    probe_terrain_asset_.emplace(std::move(asset));
}

void OffscreenRenderer::Impl::record_park_probe(bool sky_ready, const ParkProbeTerrainInputs& inputs,
                                               const std::optional<ParkCloudState>& clouds, uint64_t source_frame,
                                               RenderReport& report) {
    if (!options_.reflection_probe) return;
    // render() waits for the prior submission before starting this one.
    if (probe_terrain_) probe_terrain_->release_uploads();
    if (!source_frame || !sky_ready || !inputs.probe) {
        probe_last_frame_.reset();
        park_surface_atlas_.reset();
        probe_next_face_ = 0;
        return;
    }
    if (probe_last_frame_ == source_frame) return;
    if (!probe_last_frame_ || source_frame - 1 != *probe_last_frame_) probe_next_face_ = 0;
    probe_last_frame_ = source_frame;

    const uint32_t layer = probe_next_face_ % park_probe_face_count;
    const auto face = make_park_probe_atmosphere_face(layer, inputs.sky, inputs.probe);
    if (!face) {
        park_surface_atlas_.reset();
        probe_next_face_ = 0;
        return;
    }
    const auto terrain = probe_terrain_asset_ ? make_park_probe_terrain_draw(layer, inputs, *probe_terrain_asset_)
                                             : std::nullopt;
    const auto cloud_model = clouds && park_cloud_.pipeline.handle && park_cloud_.fingerprints == clouds->fingerprints
        ? std::optional{clouds->model} : std::nullopt;
    if (probe_next_face_ && (probe_face_has_terrain_ != terrain.has_value() || probe_face_cloud_model_ != cloud_model)) {
        probe_next_face_ = 0;
        return;
    }
    if (probe_next_face_ < park_probe_face_count) {
        if (!probe_cube_) {
            const VkDescriptorImageInfo scatter{sky_sampler_, sky_atlas_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            auto cube = std::make_unique<ParkProbeCube>(physical_, device_, scatter,
                                                       sky_atmosphere_vert_spv, park_probe_atmosphere_frag_spv);
            probe_atlas_ = std::make_unique<ParkProbeAtlas>(device_, physical_, cube->sampled_cube());
            probe_cube_ = std::move(cube);
        }
        if (terrain && !probe_terrain_) {
            const std::array prior_atlases{probe_atlas_->sampled(0), probe_atlas_->sampled(1)};
            probe_terrain_ = std::make_unique<ParkProbeTerrain>(physical_, device_, probe_cube_->render_pass(),
                commands_, *probe_terrain_asset_, prior_atlases, park_probe_terrain_vert_spv,
                park_probe_terrain_frag_spv, sampler_anisotropy_);
        }
        if (cloud_model && !probe_cloud_) {
            ParkProbeCloud::Sources sources;
            for (size_t i = 0; i < sources.size(); ++i) {
                const auto& mesh = park_cloud_.geometry[i];
                sources[i] = {park_cloud_.descriptors[i], mesh.vertices.handle, mesh.indices.handle, mesh.index_count};
            }
            probe_cloud_ = std::make_unique<ParkProbeCloud>(physical_, device_, probe_cube_->render_pass(),
                sources, park_cloud_vert_spv, park_cloud_frag_spv);
        }
        const auto previous_slot = 1 - probe_next_atlas_;
        const auto previous_atlas = probe_atlas_initialized_[previous_slot] ? std::optional{previous_slot} : std::nullopt;
        if (terrain) probe_terrain_->record_updates(commands_, layer, *terrain);
        if (cloud_model) probe_cloud_->prepare_face(commands_, layer, *face, *clouds);
        probe_cube_->record_face(commands_, layer, face->draw, [&](VkCommandBuffer command) {
            if (terrain) probe_terrain_->record_draw(command, layer, previous_atlas);
            if (cloud_model) probe_cloud_->draw_face(command, layer, *cloud_model);
        });
        probe_face_has_terrain_ = terrain.has_value();
        probe_face_cloud_model_ = cloud_model;
        report.reflection_cube_face = probe_next_face_++;
        report.reflection_terrain_drawn = terrain.has_value();
        report.reflection_clouds_drawn = cloud_model.has_value();
        return;
    }

    // Each complete cycle replaces the older slot. An interrupted cube never
    // reaches the atlas stage, so material consumers can retain the last result.
    const auto slot = probe_next_atlas_;
    probe_atlas_->record(commands_, slot, probe_atlas_initialized_[slot],
                         VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
    probe_atlas_initialized_[slot] = true;
    probe_next_atlas_ = 1 - slot;
    // The evaluated atmosphere and terrain can light materials while a cloud layer is unavailable.
    park_surface_atlas_ = probe_face_has_terrain_ ? std::optional{slot} : std::nullopt;
    probe_next_face_ = 0;
    report.reflection_atlas_updated = true;
}
