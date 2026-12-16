// Included from render.cpp after OffscreenRenderer::Impl is defined.

void OffscreenRenderer::Impl::create_park_surface_layout() {
    const std::array bindings{
        VkDescriptorSetLayoutBinding{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
        VkDescriptorSetLayoutBinding{1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
        VkDescriptorSetLayoutBinding{4, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
        VkDescriptorSetLayoutBinding{5, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
        VkDescriptorSetLayoutBinding{6, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
        VkDescriptorSetLayoutBinding{7, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
    };
    const VkDescriptorSetLayoutCreateInfo layout{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        nullptr, 0, material_shadows_ ? 6u : 2u, bindings.data()};
    check(vkCreateDescriptorSetLayout(device_, &layout, nullptr, &park_surface_scene_layout_),
          "create Park surface scene layout");
    create_park_emissive_map_layout();
}

// Emissive Park meshes can register before the first Park scene, so their material sets create this on demand.
void OffscreenRenderer::Impl::create_park_emissive_map_layout() {
    if (park_emissive_map_layout_) return;
    // Normal, mix and emission maps of an emissive exterior surface.
    const std::array maps{
        VkDescriptorSetLayoutBinding{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
        VkDescriptorSetLayoutBinding{1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
        VkDescriptorSetLayoutBinding{2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
    };
    const VkDescriptorSetLayoutCreateInfo emissive{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        nullptr, 0, static_cast<uint32_t>(maps.size()), maps.data()};
    check(vkCreateDescriptorSetLayout(device_, &emissive, nullptr, &park_emissive_map_layout_),
          "create Park emissive material layout");
}

void OffscreenRenderer::Impl::create_park_surface_scene() {
    const uint32_t slots = material_shadows_ ? 4 : 2;
    const VkDescriptorPoolSize sizes[]{
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, material_shadows_ ? 8u : 2u}, {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, slots},
    };
    const VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, 2, 2, sizes};
    check(vkCreateDescriptorPool(device_, &pool, nullptr, &park_surface_pool_), "create Park surface atlas descriptors");
    const std::array layouts{park_surface_scene_layout_, park_surface_scene_layout_};
    const VkDescriptorSetAllocateInfo allocate{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr,
        park_surface_pool_, static_cast<uint32_t>(layouts.size()), layouts.data()};
    check(vkAllocateDescriptorSets(device_, &allocate, park_surface_sets_.data()), "allocate Park surface atlas descriptors");
    create_buffer(park_surface_uniform_, park_surface_uniform_bytes,
                  VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    const VkDescriptorBufferInfo uniform{park_surface_uniform_.handle, 0, park_surface_uniform_bytes};
    for (uint32_t slot = 0; slot < park_surface_sets_.size(); ++slot) {
        const auto image = probe_atlas_->sampled(slot);
        const VkWriteDescriptorSet writes[]{
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, park_surface_sets_[slot], 0, 0, 1,
                VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &image},
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, park_surface_sets_[slot], 1, 0, 1,
                VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &uniform},
        };
        vkUpdateDescriptorSets(device_, 2, writes, 0, nullptr);
        if (material_shadows_) {
            write_material_shadow_descriptors(park_surface_sets_[slot], 4, 5);
            write_overhead_descriptor(park_surface_sets_[slot], 6);
            write_overhead_descriptor(park_surface_sets_[slot], 7, clamp_sampler_);
        }
    }
}

bool OffscreenRenderer::Impl::prepare_park_surface_pipelines() {
    if (!park_surface_scene_layout_) create_park_surface_layout();
    bool created = false;
    const auto prepare = [&](Pipeline& program, MaterialPass material, bool skinned = false) {
        if (program.handle) return;
        ensure_pipeline(program, material, skinned);
        created = true;
    };
    prepare(park_surface_, MaterialPass::park_surface);
    if (palette_layout_) prepare(skinned_park_surface_, MaterialPass::park_surface, true);
    if (has_park_vertex_tint_) {
        prepare(park_vertex_tint_surface_, MaterialPass::park_vertex_tint_surface);
        if (palette_layout_) prepare(skinned_park_vertex_tint_surface_, MaterialPass::park_vertex_tint_surface, true);
    }
    if (has_park_tint_) {
        prepare(park_tint_surface_, MaterialPass::park_tint_surface);
        if (palette_layout_) prepare(skinned_park_tint_surface_, MaterialPass::park_tint_surface, true);
    }
    if (has_park_emission_) {
        prepare(park_emissive_surface_, MaterialPass::park_emissive_surface);
        if (palette_layout_) prepare(skinned_park_emissive_surface_, MaterialPass::park_emissive_surface, true);
    }
    if (has_park_indexed_emission_) {
        prepare(park_indexed_emissive_surface_, MaterialPass::park_indexed_emissive_surface);
        prepare(skinned_park_indexed_emissive_surface_, MaterialPass::park_indexed_emissive_surface, true);
    }
    for (size_t masked = 0; masked < park_wearables_.size(); ++masked) {
        auto& material = park_wearables_[masked];
        const auto pass = masked == 2 ? MaterialPass::park_masked_hair :
                          masked ? MaterialPass::park_masked_wearable : MaterialPass::park_wearable;
        for (size_t skinned = 0; skinned < material.pipeline.size(); ++skinned)
            if (material.used[skinned]) prepare(material.pipeline[skinned], pass, skinned != 0);
    }
    return created;
}

// Each water pipeline that exists gets a stock-lit twin once the Park scene layout exists.
void OffscreenRenderer::Impl::prepare_stock_water_pipelines() {
    const std::array<std::tuple<const Pipeline*, Pipeline*, MaterialPass>, 5> variants{{
        {&ocean_, &ocean_stock_, MaterialPass::ocean},
        {&ocean_fish_, &ocean_fish_stock_, MaterialPass::ocean_fish},
        {&ocean_translucent_, &ocean_translucent_stock_, MaterialPass::ocean_translucent},
        {&river_wave_, &river_wave_stock_, MaterialPass::river_wave},
        {&river_wave_fish_, &river_wave_fish_stock_, MaterialPass::river_wave_fish},
    }};
    for (const auto& [base, stock, pass] : variants) {
        if (!base->handle || stock->handle) continue;
        stock_water_variant_ = true;
        create_pipeline(*stock, pass);
        stock_water_variant_ = false;
    }
    // The seabed's stock twin samples the same Park scene's probe atlas.
    if (seabed_.handle && !seabed_stock_.handle) create_pipeline(seabed_stock_, MaterialPass::seabed_stock);
}

void OffscreenRenderer::Impl::record_park_surface(const std::optional<SkyAtmosphereDraw>& sky,
                                                 const ParkProbeTerrainInputs& inputs,
                                                 const std::optional<ParkFacadeControls>& facade,
                                                 const std::optional<SceneTone>& tone) {
    park_surface_slot_.reset();
    if (!options_.park_surfaces || !has_park_surfaces_ || !park_surface_atlas_ || !sky || !facade ||
        !inputs.surface || !inputs.probe || !inputs.lighting)
        return;

    const auto& inverse = sky->inverse_projection;
    const std::array eye{inverse[2] / inverse[14], inverse[6] / inverse[14], inverse[10] / inverse[14], 1.f};
    if (!finite(eye) || !valid_park_facade_controls(*facade) || facade->edge_curve[1] < 0.f || facade->edge_curve[2] < 0.f)
        return;
    const auto& state = *inputs.surface;
    const auto& light = *inputs.lighting;
    const auto drum = inputs.deformation.value_or(DrumParameters{}).drum;
    const auto rgb = [](const std::array<float, 4>& color, float scale) {
        return std::array{color[0] * scale, color[1] * scale, color[2] * scale, 0.f};
    };
    const auto direction = [](const std::array<float, 3>& value) {
        return std::array{value[0], value[1], value[2], 0.f};
    };
    const auto direct = rgb(light.direct_color, light.direct_intensity);
    std::array<float, 4> ground_bounce{};
    if (inputs.ground_light) {
        const auto& color = inputs.ground_light->color;
        // The original wearable vertex stages emit the same ground light for every vertex.
        const float gain = std::clamp(-light.direction[1], 0.f, 1.f) * state.radiance_gain / std::numbers::pi_v<float>;
        ground_bounce = {color[0] * direct[0] * gain, color[1] * direct[1] * gain, color[2] * direct[2] * gain, 1.f};
    }
    const ParkSurfaceScene uniform{
        .camera_position = eye,
        .light_travel = direction(light.direction),
        .light_rgb = direct,
        // The matched stock Env rows are zero. The display terrain palette is a separate source.
        .hemisphere_top = {},
        .hemisphere_bottom = {},
        .drum_feature = {drum[0], drum[1], drum[2], state.material_response},
        .probe_controls = {inputs.probe->material_probe_gain, facade->direct_compensation, state.atlas_color_weight,
                           state.ambient_occlusion_weight},
        .feature_targets = state.material_response_controls,
        .surface_controls = {state.environment_override, facade->feature_albedo, facade->edge_grazing, state.grass_edge_blend},
        .edge_direction = direction(facade->edge_direction),
        .edge_color = facade->edge_color,
        .edge_view_axis = direction(facade->edge_view_axis),
        .edge_curve = facade->edge_curve,
        .tone = tone ? std::array{tone->log_exposure, tone->saturation, 1.f, 0.f} : std::array<float, 4>{},
        .scatter_color = sky->parameters.lobes,
        .scatter_range = inputs.entrance ? std::array{inputs.entrance->scatter_range[0],
            inputs.entrance->scatter_range[1], sky->parameters.exposure[0], sky->parameters.exposure[1]} :
            std::array<float, 4>{},
        .ground_bounce = ground_bounce,
    };
    prepare_park_surface_pipelines();
    if (!park_surface_pool_) create_park_surface_scene();
    if (ocean_stock_water_ || river_stock_water_) prepare_stock_water_pipelines();

    constexpr auto transfer = VK_PIPELINE_STAGE_TRANSFER_BIT;
    constexpr auto fragment = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    VkBufferMemoryBarrier barrier{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER, nullptr,
        VK_ACCESS_UNIFORM_READ_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED,
        park_surface_uniform_.handle, 0, park_surface_uniform_bytes};
    vkCmdPipelineBarrier(commands_, fragment, transfer, 0, 0, nullptr, 1, &barrier, 0, nullptr);
    vkCmdUpdateBuffer(commands_, park_surface_uniform_.handle, 0, sizeof(uniform), &uniform);
    const auto pending = std::span(park_surface_grazing_).subspan(uploaded_park_surface_grazing_);
    if (!pending.empty()) {
        const auto offset = sizeof(uniform) + uploaded_park_surface_grazing_ * sizeof(ParkSurfaceGrazing);
        vkCmdUpdateBuffer(commands_, park_surface_uniform_.handle, offset, pending.size_bytes(), pending.data());
        uploaded_park_surface_grazing_ = park_surface_grazing_.size();
    }
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_UNIFORM_READ_BIT;
    vkCmdPipelineBarrier(commands_, transfer, fragment, 0, 0, nullptr, 1, &barrier, 0, nullptr);
    park_surface_slot_ = park_surface_atlas_;
}

constexpr uint32_t indoor_local_light_header_bytes = sizeof(float) * 4 + sizeof(int32_t) * 4;
constexpr uint32_t indoor_local_light_cell_bytes = sizeof(IndoorLightCell) * indoor_light_cell_count;
constexpr uint32_t indoor_local_light_storage_bytes = indoor_local_light_header_bytes + indoor_local_light_cell_bytes +
                                                     sizeof(IndoorLocalLight) * max_indoor_local_lights;

void OffscreenRenderer::Impl::create_indoor_surface_scene() {
    const std::array bindings{
        VkDescriptorSetLayoutBinding{0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1,
                                     VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        VkDescriptorSetLayoutBinding{1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        VkDescriptorSetLayoutBinding{2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        VkDescriptorSetLayoutBinding{3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
    };
    create_descriptor(bindings, indoor_surface_layout_, indoor_surface_pool_, indoor_surface_set_);
    create_buffer(indoor_surface_uniform_, sizeof(IndoorSurfaceScene),
                  VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    write_buffer_descriptor(indoor_surface_set_, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, indoor_surface_uniform_,
                            sizeof(IndoorSurfaceScene));
    create_buffer(indoor_local_lights_buffer_, indoor_local_light_storage_bytes,
                  VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    write_buffer_descriptor(indoor_surface_set_, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, indoor_local_lights_buffer_,
                            indoor_local_light_storage_bytes, 3);
}

void OffscreenRenderer::Impl::record_indoor_surface(std::optional<IndoorSurfaceScene> scene,
                                                       const std::optional<VkDescriptorImageInfo>& probe,
                                                       const IndoorLocalLights* local_lights) {
    const bool update = indoor_surface_set_ && (scene || indoor_surface_ready_ || !indoor_surface_initialized_);
    indoor_projected_shade_active_ = scene && scene->shade_controls[0] > 0.f && scene->shade_controls[1] > 0.f;
    indoor_surface_ready_ = scene.has_value();
    indoor_surface_probe_ready_ = scene && probe.has_value();
    indoor_local_lights_active_ = scene && local_lights;
    if (!update) return;
    indoor_surface_initialized_ = true;
    if (!scene) scene.emplace();
    // Both receiver branches always bind a valid descriptor, including outside a qualified room.
    const VkDescriptorImageInfo fallback{texture_sampler_, texture_images_.front().view,
                                         VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const auto image = probe.value_or(fallback);
    if (indoor_surface_probe_view_ != image.imageView) {
        const VkWriteDescriptorSet write{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet = indoor_surface_set_, .dstBinding = 1, .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &image};
        vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
        indoor_surface_probe_view_ = image.imageView;
    }
    const auto shade = room_projection_.imageView ? room_projection_ : fallback;
    if (indoor_surface_shade_view_ != shade.imageView) {
        const VkWriteDescriptorSet write{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet = indoor_surface_set_, .dstBinding = 2, .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &shade};
        vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
        indoor_surface_shade_view_ = shade.imageView;
    }
    scene->probe_controls[0] = indoor_surface_probe_ready_ ? 1.f : 0.f;
    scene->probe_controls[3] = indoor_local_lights_active_ ? 1.f : 0.f;
    if (indoor_local_lights_active_ && (!cached_indoor_local_lights_ || *cached_indoor_local_lights_ != *local_lights)) {
        const VkDeviceSize start = indoor_local_light_header_bytes + indoor_local_light_cell_bytes;
        const VkDeviceSize light_bytes = local_lights->lights.size() * sizeof(IndoorLocalLight);
        const std::array<uint32_t, 4> dimensions{local_lights->dimensions[0], local_lights->dimensions[1], 0, 0};
        VkBufferMemoryBarrier storage{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER, nullptr,
            VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED,
            indoor_local_lights_buffer_.handle, 0, start + light_bytes};
        vkCmdPipelineBarrier(commands_, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             0, 0, nullptr, 1, &storage, 0, nullptr);
        vkCmdUpdateBuffer(commands_, storage.buffer, 0, sizeof(local_lights->grid), local_lights->grid.data());
        vkCmdUpdateBuffer(commands_, storage.buffer, sizeof(local_lights->grid), sizeof(dimensions), dimensions.data());
        vkCmdUpdateBuffer(commands_, storage.buffer, indoor_local_light_header_bytes,
                          indoor_local_light_cell_bytes, local_lights->cells.data());
        vkCmdUpdateBuffer(commands_, storage.buffer, start, light_bytes, local_lights->lights.data());
        storage.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        storage.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(commands_, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                             0, 0, nullptr, 1, &storage, 0, nullptr);
        cached_indoor_local_lights_ = *local_lights;
    }
    constexpr auto transfer = VK_PIPELINE_STAGE_TRANSFER_BIT;
    constexpr auto fragment = VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    VkBufferMemoryBarrier barrier{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER, nullptr,
        VK_ACCESS_UNIFORM_READ_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED,
        indoor_surface_uniform_.handle, 0, sizeof(IndoorSurfaceScene)};
    vkCmdPipelineBarrier(commands_, fragment, transfer, 0, 0, nullptr, 1, &barrier, 0, nullptr);
    vkCmdUpdateBuffer(commands_, indoor_surface_uniform_.handle, 0, sizeof(IndoorSurfaceScene), &*scene);
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_UNIFORM_READ_BIT;
    vkCmdPipelineBarrier(commands_, transfer, fragment, 0, 0, nullptr, 1, &barrier, 0, nullptr);
}

void OffscreenRenderer::Impl::draw_park_surface(const VertexConstants& constants, const MeshOffsets& mesh,
                                               uint32_t count, uint32_t first, RenderReport& report,
                                               uint32_t emission_material) {
    const auto& surface = *mesh.park_surface;
    const bool indoors = surface.indoor_roughness_scale.has_value();
    const bool skinned = mesh.joint_count != 0;
    const bool wearable = surface.wearable();
    const bool masked = surface.opacity.has_value();
    const auto& skylight = surface.indoor_skylight;
    const auto& program = skylight ? indoor_skylight_ : surface.indoor_light_mask ? indoor_light_mask_ :
                          indoors ? (skinned ? skinned_indoor_surface_ : indoor_surface_) :
                          wearable ? park_wearables_[surface.masked_hair() ? 2 : masked].pipeline[skinned] :
                          surface.indexed_emission ?
                              (skinned ? skinned_park_indexed_emissive_surface_ : park_indexed_emissive_surface_) :
                          surface.emission ? (skinned ? skinned_park_emissive_surface_ : park_emissive_surface_) :
                          surface.tint && !surface.tint->mask ?
                              (skinned ? skinned_park_vertex_tint_surface_ : park_vertex_tint_surface_) :
                          surface.tint ? (skinned ? skinned_park_tint_surface_ : park_tint_surface_) :
                          (skinned ? skinned_park_surface_ : park_surface_);
    static_assert(park_surface_material_offset == light_offset);
    const auto environment = indoors ? indoor_surface_set_ : park_surface_sets_[*park_surface_slot_];
    const auto fourth_set = skylight ? texture_sets_[skylight->texture] : palette_set_;
    const std::array sets{texture_sets_[surface.albedo], surface.maps, environment, fourth_set};
    vkCmdBindPipeline(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, program.handle);
    if (material_shadows_ && !indoors)
        vkCmdSetStencilReference(commands_, VK_STENCIL_FACE_FRONT_AND_BACK, material_shadow_ready_);
    vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, program.layout, 0,
                            skinned || skylight ? 4u : 3u, sets.data(), 0, nullptr);
    if (surface.indexed_emission)
        vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, program.layout, 4, 1,
                                &surface_emission_set_, 0, nullptr);
    vkCmdPushConstants(commands_, program.layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(constants), &constants);
    if (indoors) {
        if (skylight)
            vkCmdPushConstants(commands_, program.layout, VK_SHADER_STAGE_FRAGMENT_BIT, sizeof(VertexConstants),
                               sizeof(skylight->uv), skylight->uv.data());
        struct {
            float dielectric_f0, roughness_scale, environment_intensity;
            uint32_t directional_probe;
        } room_material{surface.dielectric_f0, *surface.indoor_roughness_scale,
                        surface.indoor_environment_intensity.value_or(0.f), surface.indoor_environment_intensity.has_value()};
        static_assert(sizeof(room_material) == sizeof(ParkSurfacePush));
        vkCmdPushConstants(commands_, program.layout, VK_SHADER_STAGE_FRAGMENT_BIT, park_surface_material_offset,
                           sizeof(room_material), &room_material);
    } else {
        // The emissive variant reads its intensity from the feature slot and fixes feature at 1.
        // The indexed variant reads its surface emission entry index from that slot.
        const ParkSurfacePush material{surface.dielectric_f0,
                                       surface.indexed_emission ? std::bit_cast<float>(emission_material) :
                                       surface.emission ? surface.emission_intensity : 1.f,
                                       (surface.grazing_profile & ~park_alpha_roughness_flag) |
                                           (surface.alpha_roughness ? park_alpha_roughness_flag : 0u),
                                       surface.probe_roughness_floor};
        const auto& camera = constants.camera;
        const std::array wearable_material{surface.dielectric_f0, camera[12], camera[13], camera[14]};
        static_assert(sizeof(wearable_material) == sizeof(material));
        vkCmdPushConstants(commands_, program.layout, VK_SHADER_STAGE_FRAGMENT_BIT, park_surface_material_offset,
                           sizeof(material), wearable ? static_cast<const void*>(wearable_material.data()) : &material);
    }
    vkCmdDrawIndexed(commands_, mesh.index_count, count, mesh.first_index, mesh.first_vertex, first);
    ++report.draws;
    if (indoors) {
        ++report.indoor_surface_draws;
        report.indoor_local_light_draws += indoor_local_lights_active_ && surface.indoor_environment_intensity.has_value();
        report.indoor_projected_shade_draws += indoor_projected_shade_active_;
    }
    else ++report.park_surface_draws;
    report.material_shadow_park_draws += !indoors && material_shadow_ready_;
    if (masked) ++report.park_masked_wearable_draws;
    else if (wearable) ++report.park_wearable_draws[skinned];
    else if (surface.equipment) ++report.park_tool_draws;
    report.triangles += uint64_t{mesh.index_count / 3} * count;
}
