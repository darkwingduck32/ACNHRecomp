// Included from render.cpp after OffscreenRenderer::Impl is defined.

void OffscreenRenderer::Impl::register_park_probe_terrain(ProbeTerrainAsset asset) {
    if (probe_terrain_asset_) throw std::logic_error("reflection terrain is already registered");
    probe_terrain_asset_.emplace(std::move(asset));
}

void OffscreenRenderer::Impl::create_park_probe_targets() {
    const VkDescriptorImageInfo scatter{sky_sampler_, sky_atlas_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    auto cube = std::make_unique<ParkProbeCube>(physical_, device_, scatter, sky_atmosphere_vert_spv,
                                                park_probe_atmosphere_frag_spv);
    probe_atlas_ = std::make_unique<ParkProbeAtlas>(device_, physical_, cube->sampled_cube());
    probe_cube_ = std::move(cube);
}

void OffscreenRenderer::Impl::create_park_probe_terrain() {
    const std::array prior_atlases{probe_atlas_->sampled(0), probe_atlas_->sampled(1)};
    probe_terrain_ = std::make_unique<ParkProbeTerrain>(physical_, device_, probe_cube_->render_pass(),
        commands_, *probe_terrain_asset_, prior_atlases, park_probe_terrain_vert_spv,
        park_probe_terrain_frag_spv, sampler_anisotropy_);
}

void OffscreenRenderer::Impl::create_park_probe_cloud() {
    ParkProbeCloud::Sources sources;
    for (size_t i = 0; i < sources.size(); ++i) {
        const auto& mesh = park_cloud_.geometry[i];
        sources[i] = {park_cloud_.descriptors[i], mesh.vertices.handle, mesh.indices.handle, mesh.index_count};
    }
    probe_cloud_ = std::make_unique<ParkProbeCloud>(physical_, device_, probe_cube_->render_pass(),
        sources, park_cloud_vert_spv, park_cloud_frag_spv);
}

OutdoorPrewarmResult OffscreenRenderer::Impl::prewarm_outdoor_scene(const std::array<float, 16>& camera,
    const ParkProbeTerrainInputs& inputs, const std::optional<ParkCloudState>& clouds,
    const std::optional<ParkFacadeControls>& facade) {
    OutdoorPrewarmResult result;
    const auto view = inverse(camera);
    if (!inputs.sky || !valid_park_sky_atmosphere(*inputs.sky) || !view || (*view)[14] == 0.f) return result;
    if (!sky_graphics_.handle) {
        create_sky_resources();
        result.sky = true;
    }
    if (!options_.reflection_probe || !make_park_probe_atmosphere_face(0, inputs.sky, inputs.probe)) return result;

    if (!probe_cube_) {
        create_park_probe_targets();
        result.probe_targets = true;
    }
    if (!probe_terrain_ && probe_terrain_asset_ && make_park_probe_terrain_draw(0, inputs, *probe_terrain_asset_)) {
        // Retire the loading card's renderer submission before reusing this command pool.
        wait_for_submission();
        check(vkResetCommandPool(device_, command_pool_, 0), "reset Park probe terrain upload commands");
        const VkCommandBufferBeginInfo upload{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
            .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
        check(vkBeginCommandBuffer(commands_, &upload), "begin Park probe terrain upload");
        create_park_probe_terrain();
        submit_commands();
        probe_terrain_->release_uploads();
        result.probe_terrain = true;
    }
    if (!probe_cloud_ && clouds && valid_park_clouds(*clouds) && ready_park_cloud_seed(clouds)) {
        create_park_probe_cloud();
        result.probe_clouds = true;
    }
    const std::array eye{(*view)[2] / (*view)[14], (*view)[6] / (*view)[14], (*view)[10] / (*view)[14]};
    if (probe_terrain_ && options_.park_surfaces && has_park_surfaces_ && inputs.surface && inputs.lighting &&
        facade && valid_park_facade_controls(*facade) && facade->edge_curve[1] >= 0.f && facade->edge_curve[2] >= 0.f &&
        finite(eye)) {
        result.park_materials = prepare_park_surface_pipelines();
        if (!park_surface_atlas_ && inputs.probe && make_park_probe_terrain_draw(0, inputs, *probe_terrain_asset_)) {
            // Finish the cold atlas from one evaluated outdoor state while the loading card is up.
            wait_for_submission();
            check(vkResetCommandPool(device_, command_pool_, 0), "reset outdoor reflection warmup commands");
            const VkCommandBufferBeginInfo warmup{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
            check(vkBeginCommandBuffer(commands_, &warmup), "begin outdoor reflection warmup");
            record_sky_atlas(inputs.sky->scatter);
            probe_next_face_ = 0;
            probe_last_frame_.reset();
            RenderReport report;
            for (uint32_t step = 0; step <= park_probe_face_count; ++step)
                record_park_probe_step(inputs, clouds, report);
            submit_commands();
            result.probe_atlas = park_surface_atlas_.has_value();
        }
    }
    return result;
}

void OffscreenRenderer::Impl::record_park_probe(bool sky_ready, const ParkProbeTerrainInputs& inputs,
                                               const std::optional<ParkCloudState>& clouds, uint64_t source_frame,
                                               RenderReport& report) {
    if (!options_.reflection_probe) return;
    // render() waits for the prior submission before starting this one.
    if (probe_terrain_) probe_terrain_->release_uploads();
    if (!source_frame || !sky_ready || !inputs.probe) {
        probe_after_present_frame_.reset();
        probe_last_frame_.reset();
        probe_next_face_ = 0;
        return;
    }
    if (probe_last_frame_ == source_frame) return;
    if (!probe_last_frame_ || source_frame - 1 != *probe_last_frame_) probe_next_face_ = 0;
    probe_last_frame_ = source_frame;
    if (options_.defer_outdoor_probe && park_surface_atlas_) {
        probe_after_present_frame_ = source_frame;
        return;
    }
    record_park_probe_step(inputs, clouds, report);
}

std::optional<RenderReport> OffscreenRenderer::Impl::advance_outdoor_probe(const ParkProbeTerrainInputs& inputs,
    const std::optional<ParkCloudState>& clouds, uint64_t source_frame) {
    if (probe_after_present_frame_ != source_frame) return std::nullopt;
    probe_after_present_frame_.reset();
    wait_for_submission();
    check(vkResetCommandPool(device_, command_pool_, 0), "reset deferred Park probe commands");
    const VkCommandBufferBeginInfo begin{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    check(vkBeginCommandBuffer(commands_, &begin), "begin deferred Park probe commands");
    RenderReport report;
    record_park_probe_step(inputs, clouds, report);
    submit_commands();
    if (probe_terrain_) probe_terrain_->release_uploads();
    return report;
}

void OffscreenRenderer::Impl::record_park_probe_step(const ParkProbeTerrainInputs& inputs,
                                                    const std::optional<ParkCloudState>& clouds,
                                                    RenderReport& report) {
    const uint32_t layer = probe_next_face_ % park_probe_face_count;
    const auto face = make_park_probe_atmosphere_face(layer, inputs.sky, inputs.probe);
    if (!face) {
        probe_next_face_ = 0;
        return;
    }
    const auto terrain = probe_terrain_asset_ ? make_park_probe_terrain_draw(layer, inputs, *probe_terrain_asset_)
                                             : std::nullopt;
    const auto cloud_seed = ready_park_cloud_seed(clouds);
    const auto cloud = cloud_seed ? std::optional{std::pair{clouds->model, *cloud_seed}} : std::nullopt;
    if (probe_next_face_ && (probe_face_has_terrain_ != terrain.has_value() || probe_face_clouds_ != cloud)) {
        probe_next_face_ = 0;
        return;
    }
    if (probe_next_face_ < park_probe_face_count) {
        if (!probe_cube_) create_park_probe_targets();
        if (terrain && !probe_terrain_) create_park_probe_terrain();
        if (cloud && !probe_cloud_) create_park_probe_cloud();
        const auto previous_slot = 1 - probe_next_atlas_;
        const auto previous_atlas = park_surface_atlas_ ? park_surface_atlas_ :
            (probe_atlas_initialized_[previous_slot] ? std::optional{previous_slot} : std::nullopt);
        if (terrain) probe_terrain_->record_updates(commands_, layer, *terrain);
        if (cloud) probe_cloud_->prepare_face(commands_, layer, *face, *clouds);
        probe_cube_->record_face(commands_, layer, face->draw, [&](VkCommandBuffer command) {
            if (terrain) probe_terrain_->record_draw(command, layer, previous_atlas);
            if (cloud) probe_cloud_->draw_face(command, layer, cloud->first);
        });
        probe_face_has_terrain_ = terrain.has_value();
        probe_face_clouds_ = cloud;
        report.reflection_cube_face = probe_next_face_++;
        report.reflection_terrain_drawn = terrain.has_value();
        report.reflection_clouds_drawn = cloud.has_value();
        return;
    }

    // Each complete cycle replaces the older slot. An interrupted cube never
    // reaches the atlas stage, so material consumers can retain the last result.
    // Keep the last terrain atlas intact across cards, indoor views, and sky-only cycles.
    const auto slot = park_surface_atlas_ ? 1 - *park_surface_atlas_ : probe_next_atlas_;
    // A terrain atlas also lights the path-B outdoor materials through its diffuse level.
    if (probe_face_has_terrain_ && !probe_ambient_readback_.handle) {
        create_buffer(probe_ambient_readback_, probe_ambient_bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        check(vkMapMemory(device_, probe_ambient_readback_.memory, 0, VK_WHOLE_SIZE, 0, &probe_ambient_mapping_),
              "vkMapMemory (probe ambient)");
    }
    // Stock 932dcd22d8d82ad3 adds the sun to the projected atlas as one GGX lobe (the dome
    // itself carries no direct disc). A raw stock atlas at the swim witness gives a lobe of
    // roughness 0.1775 tinted by the shading light at 0.0024 of its radiance.
    std::vector<ParkProbeLobe> sun_lobe;
    if (inputs.lighting && valid_environment_lighting(*inputs.lighting)) {
        const auto& light = *inputs.lighting;
        constexpr float lobe_roughness = 0.1775f, lobe_gain = 0.0024f;
        const float scale = light.direct_intensity * lobe_gain;
        sun_lobe.push_back({{light.direction[0], light.direction[1], -light.direction[2]}, lobe_roughness,
                            {light.direct_color[0] * scale, light.direct_color[1] * scale, light.direct_color[2] * scale}});
    }
    probe_atlas_->record(commands_, slot, probe_atlas_initialized_[slot],
                         VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, sun_lobe, {},
                         probe_face_has_terrain_ ? probe_ambient_readback_.handle : VK_NULL_HANDLE);
    probe_ambient_pending_ |= probe_face_has_terrain_;
    probe_atlas_initialized_[slot] = true;
    probe_next_atlas_ = 1 - slot;
    // The evaluated atmosphere and terrain can light materials while a cloud layer is unavailable.
    if (probe_face_has_terrain_) park_surface_atlas_ = slot;
    probe_next_face_ = 0;
    report.reflection_atlas_updated = true;
}
