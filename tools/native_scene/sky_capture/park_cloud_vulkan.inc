// Included from render.cpp after OffscreenRenderer::Impl is defined.

static std::array<ParkCloudState::Row, 3> park_cloud_camera_model(
    std::array<ParkCloudState::Row, 3> model, const ParkCloudState::Row& eye) {
    for (size_t row = 0; row < model.size(); ++row) model[row][3] = eye[row];

    // The wider outdoor camera levels the dome and retains its original horizon depression.
    const float scale = std::sqrt(model[0][0] * model[0][0] + model[1][0] * model[1][0] +
                                  model[2][0] * model[2][0]);
    if (scale < .1f || scale > 4.f) return model;
    const float squared_scale = scale * scale;
    for (size_t a = 0; a < 3; ++a) {
        for (size_t b = a; b < 3; ++b) {
            const float dot = model[0][a] * model[0][b] + model[1][a] * model[1][b] + model[2][a] * model[2][b];
            if (std::abs(dot - (a == b ? squared_scale : 0.f)) > .01f * squared_scale) return model;
        }
    }
    const auto& [xx, xy, xz, tx] = model[0];
    const auto& [yx, yy, yz, ty] = model[1];
    const auto& [zx, zy, zz, tz] = model[2];
    const float orientation = xx * (yy * zz - yz * zy) - xy * (yx * zz - yz * zx) + xz * (yx * zy - yy * zx);
    const float horizontal = std::hypot(xx, zx);
    if (orientation < .99f * scale * squared_scale || yy < .866f * scale || horizontal < .5f * scale)
        return model;
    const float x = xx / horizontal * scale, z = zx / horizontal * scale;
    const float depression = 525.18f * std::hypot(yx, yz);
    return {{{x, 0.f, -z, tx}, {0.f, scale, 0.f, ty - depression}, {z, 0.f, x, tz}}};
}

void OffscreenRenderer::Impl::register_park_clouds(const ParkCloudAsset& asset) {
    if (park_cloud_.pipeline.handle) throw std::logic_error("CloudVR is already registered");
    const auto zero = [](uint64_t value) { return value == 0; };
    if (std::ranges::any_of(asset.fingerprints, zero) ||
        asset.weather_seeds.size() != asset.weather_seed_fingerprints.size() ||
        std::ranges::any_of(asset.weather_seed_fingerprints, zero))
        throw std::invalid_argument("missing CloudVR texture identities");
    const auto checked_texture_bytes = [](std::span<const Texture> textures) {
        VkDeviceSize bytes{};
        for (const auto& texture : textures) {
            if (!texture.width || !texture.height || texture.width > 1024 || texture.height > 1024 ||
                texture.srgb || texture.bc5_signed || texture.rgba.size() != texture_payload_bytes(texture) ||
                !valid_texture_mips(texture))
                throw std::invalid_argument("invalid CloudVR texture");
            bytes += texture_storage_bytes(texture);
        }
        return bytes;
    };
    const auto texture_bytes = checked_texture_bytes(asset.textures);
    const auto weather_bytes = checked_texture_bytes(asset.weather_seeds);
    for (const auto& geometry : asset.geometry) {
        if (geometry.vertices.empty() || geometry.vertices.size() > 65536 || geometry.indices.empty() ||
            geometry.indices.size() > 65536 || geometry.indices.size() % 3 ||
            !std::ranges::all_of(geometry.indices, [&](uint32_t index) { return index < geometry.vertices.size(); }) ||
            !std::ranges::all_of(geometry.vertices, [](const auto& vertex) {
                return finite(vertex.position) && finite(vertex.uv0) && finite(vertex.uv1) &&
                       vertex.coverage >= 0.f && vertex.coverage <= 1.f;
            })) throw std::invalid_argument("invalid CloudVR geometry");
    }

    wait_for_submission();
    check(vkResetCommandPool(device_, command_pool_, 0), "vkResetCommandPool (CloudVR)");
    try {
        auto& gpu = park_cloud_;
        upload_texture_images(asset.textures, gpu.textures, texture_bytes);
        if (weather_bytes) {
            check(vkResetCommandPool(device_, command_pool_, 0), "vkResetCommandPool (CloudVR weather)");
            gpu.weather_seeds.resize(asset.weather_seeds.size());
            upload_texture_images(asset.weather_seeds, gpu.weather_seeds, weather_bytes);
        }
        const auto upload = [&](Buffer& buffer, std::span<const std::byte> source, VkBufferUsageFlags use) {
            create_buffer(buffer, source.size_bytes(), use);
            void* mapping{};
            check(vkMapMemory(device_, buffer.memory, 0, VK_WHOLE_SIZE, 0, &mapping), "vkMapMemory (CloudVR geometry)");
            std::memcpy(mapping, source.data(), source.size_bytes());
            vkUnmapMemory(device_, buffer.memory);
        };
        for (size_t i = 0; i < asset.geometry.size(); ++i) {
            const auto& source = asset.geometry[i];
            auto& geometry = gpu.geometry[i];
            upload(geometry.vertices, std::as_bytes(std::span(source.vertices)), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
            upload(geometry.indices, std::as_bytes(std::span(source.indices)), VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
            geometry.index_count = static_cast<uint32_t>(source.indices.size());
        }

        create_buffer(gpu.uniform, sizeof(ParkCloudDraw), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
        check(vkMapMemory(device_, gpu.uniform.memory, 0, VK_WHOLE_SIZE, 0, &gpu.mapping), "vkMapMemory (CloudVR constants)");
        VkSamplerCreateInfo sampler{.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
            .magFilter = VK_FILTER_LINEAR, .minFilter = VK_FILTER_LINEAR,
            .mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR,
            .addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT, .addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT,
            .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
            .anisotropyEnable = sampler_anisotropy_,
            .maxAnisotropy = sampler_anisotropy_ ? std::min(float(park_cloud_anisotropy), properties_.limits.maxSamplerAnisotropy) : 1.f,
            .maxLod = park_cloud_max_lod};
        check(vkCreateSampler(device_, &sampler, nullptr, &gpu.samplers[0]), "vkCreateSampler (CloudVR repeat)");
        sampler.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        check(vkCreateSampler(device_, &sampler, nullptr, &gpu.samplers[1]), "vkCreateSampler (CloudVR clamp V)");

        constexpr std::array bindings{
            VkDescriptorSetLayoutBinding{0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1,
                                         VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT},
            VkDescriptorSetLayoutBinding{1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
            VkDescriptorSetLayoutBinding{2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
            VkDescriptorSetLayoutBinding{3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
            VkDescriptorSetLayoutBinding{4, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
        };
        const VkDescriptorSetLayoutCreateInfo descriptor{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .bindingCount = static_cast<uint32_t>(bindings.size()), .pBindings = bindings.data()};
        check(vkCreateDescriptorSetLayout(device_, &descriptor, nullptr, &gpu.descriptor_layout),
              "vkCreateDescriptorSetLayout (CloudVR)");
        constexpr auto model_count = static_cast<uint32_t>(park_cloud_names.size());
        constexpr auto texture_count = static_cast<uint32_t>(park_cloud_texture_names.size());
        constexpr VkDescriptorPoolSize sizes[]{
            {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, model_count},
            {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, model_count * texture_count},
        };
        const VkDescriptorPoolCreateInfo pool{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .maxSets = model_count, .poolSizeCount = static_cast<uint32_t>(std::size(sizes)), .pPoolSizes = sizes};
        check(vkCreateDescriptorPool(device_, &pool, nullptr, &gpu.descriptor_pool), "vkCreateDescriptorPool (CloudVR)");
        std::array<VkDescriptorSetLayout, model_count> layouts;
        layouts.fill(gpu.descriptor_layout);
        const VkDescriptorSetAllocateInfo allocate{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool = gpu.descriptor_pool, .descriptorSetCount = model_count, .pSetLayouts = layouts.data()};
        check(vkAllocateDescriptorSets(device_, &allocate, gpu.descriptors.data()), "vkAllocateDescriptorSets (CloudVR)");
        for (uint32_t model = 0; model < model_count; ++model) {
            const auto set = gpu.descriptors[model];
            write_buffer_descriptor(set, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, gpu.uniform, sizeof(ParkCloudDraw));
            std::array<VkDescriptorImageInfo, texture_count> views{};
            std::array<VkWriteDescriptorSet, texture_count> writes{};
            for (uint32_t i = 0; i < texture_count; ++i) {
                views[i] = {gpu.samplers[asset.clamp_v[model][i]], gpu.textures[i].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
                writes[i] = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = i + 1,
                             .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                             .pImageInfo = &views[i]};
            }
            vkUpdateDescriptorSets(device_, texture_count, writes.data(), 0, nullptr);
        }
        create_park_cloud_pipeline();
        gpu.fingerprints = asset.fingerprints;
        gpu.clamp_v = asset.clamp_v;
        gpu.weather_seed_fingerprints = asset.weather_seed_fingerprints;
    } catch (...) {
        destroy_park_clouds();
        throw;
    }
}

std::optional<size_t> OffscreenRenderer::Impl::ready_park_cloud_seed(const std::optional<ParkCloudState>& cloud) const {
    if (!cloud || !park_cloud_.pipeline.handle) return std::nullopt;
    return park_cloud_seed_index(*cloud, park_cloud_.fingerprints, park_cloud_.weather_seed_fingerprints);
}

void OffscreenRenderer::Impl::select_park_cloud_seed(size_t seed) {
    auto& gpu = park_cloud_;
    if (seed == gpu.active_seed) return;

    // Rendering has retired the previous submission before changing the shared sets.
    const auto& image = seed ? gpu.weather_seeds[seed - 1] : gpu.textures[park_cloud_weather_slot];
    std::array<VkDescriptorImageInfo, park_cloud_names.size()> views{};
    std::array<VkWriteDescriptorSet, park_cloud_names.size()> writes{};
    for (size_t model = 0; model < writes.size(); ++model) {
        views[model] = {gpu.samplers[gpu.clamp_v[model][park_cloud_weather_slot]], image.view,
                        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        writes[model] = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = gpu.descriptors[model],
            .dstBinding = park_cloud_weather_slot + 1, .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &views[model]};
    }
    vkUpdateDescriptorSets(device_, static_cast<uint32_t>(writes.size()), writes.data(), 0, nullptr);
    if (probe_cloud_) probe_cloud_->update_seed(gpu.descriptors);
    gpu.active_seed = seed;
}

void OffscreenRenderer::Impl::create_park_cloud_pipeline() {
    auto& gpu = park_cloud_;
    auto& program = gpu.pipeline;
    const VkPipelineLayoutCreateInfo layout{.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 1, .pSetLayouts = &gpu.descriptor_layout};
    check(vkCreatePipelineLayout(device_, &layout, nullptr, &program.layout), "vkCreatePipelineLayout (CloudVR)");
    program.vertex = create_shader(park_cloud_vert_spv);
    program.fragment = create_shader(park_cloud_frag_spv);
    VkPipelineShaderStageCreateInfo stages[]{
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT,
         .module = program.vertex, .pName = "main"},
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
         .module = program.fragment, .pName = "main"},
    };
    constexpr VkVertexInputBindingDescription stream{0, sizeof(ParkCloudVertex), VK_VERTEX_INPUT_RATE_VERTEX};
    constexpr VkVertexInputAttributeDescription attributes[]{
        {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(ParkCloudVertex, position)},
        {1, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(ParkCloudVertex, uv0)},
        {2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(ParkCloudVertex, uv1)},
        {3, 0, VK_FORMAT_R32_SFLOAT, offsetof(ParkCloudVertex, coverage)},
    };
    const VkPipelineVertexInputStateCreateInfo vertex{.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
        .vertexBindingDescriptionCount = 1, .pVertexBindingDescriptions = &stream,
        .vertexAttributeDescriptionCount = static_cast<uint32_t>(std::size(attributes)), .pVertexAttributeDescriptions = attributes};
    const VkPipelineInputAssemblyStateCreateInfo assembly{.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
        .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
    const VkViewport viewport{0, 0, float(extent_.width), float(extent_.height), 0, 1};
    const VkRect2D scissor{{0, 0}, extent_};
    const VkPipelineViewportStateCreateInfo view{.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
        .viewportCount = 1, .pViewports = &viewport, .scissorCount = 1, .pScissors = &scissor};
    const VkPipelineRasterizationStateCreateInfo raster{.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
        .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_BACK_BIT,
        .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE, .lineWidth = 1.f};
    const VkPipelineMultisampleStateCreateInfo sampling{.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
        .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
    const VkPipelineDepthStencilStateCreateInfo depth{.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
        .depthTestEnable = VK_TRUE, .depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL};
    const VkPipelineColorBlendAttachmentState attachment{.blendEnable = VK_TRUE,
        .srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA, .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
        .colorBlendOp = VK_BLEND_OP_ADD, .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
        .dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, .alphaBlendOp = VK_BLEND_OP_ADD,
        .colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT};
    const VkPipelineColorBlendStateCreateInfo blend{.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
        .attachmentCount = 1, .pAttachments = &attachment};
    VkGraphicsPipelineCreateInfo info{.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
        .stageCount = static_cast<uint32_t>(std::size(stages)), .pStages = stages, .pVertexInputState = &vertex,
        .pInputAssemblyState = &assembly, .pViewportState = &view, .pRasterizationState = &raster,
        .pMultisampleState = &sampling, .pDepthStencilState = &depth, .pColorBlendState = &blend,
        .layout = program.layout, .renderPass = render_pass_};
    check(vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &info, nullptr, &program.handle),
          "vkCreateGraphicsPipelines (CloudVR)");
    if (sky_tone_.pass) {
        stages[1].pSpecializationInfo = &linear_sky_stage;
        info.pDepthStencilState = nullptr;
        info.renderPass = sky_tone_.pass;
        check(vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &info, nullptr, &gpu.linear),
              "vkCreateGraphicsPipelines (CloudVR radiance)");
    }
}

void OffscreenRenderer::Impl::draw_park_clouds(ParkCloudModel model, bool linear) {
    const auto& gpu = park_cloud_;
    const auto variant = static_cast<size_t>(model);
    const auto& mesh = gpu.geometry[variant];
    vkCmdBindPipeline(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, linear ? gpu.linear : gpu.pipeline.handle);
    vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, gpu.pipeline.layout, 0, 1,
                            &gpu.descriptors[variant], 0, nullptr);
    constexpr VkDeviceSize offset{};
    vkCmdBindVertexBuffers(commands_, 0, 1, &mesh.vertices.handle, &offset);
    vkCmdBindIndexBuffer(commands_, mesh.indices.handle, 0, VK_INDEX_TYPE_UINT32);
    vkCmdDrawIndexed(commands_, mesh.index_count, 1, 0, 0, 0);
}

void OffscreenRenderer::Impl::destroy_park_clouds() {
    auto& gpu = park_cloud_;
    vkDestroyPipeline(device_, gpu.linear, nullptr);
    destroy_pipeline(gpu.pipeline);
    if (gpu.descriptor_pool) vkDestroyDescriptorPool(device_, gpu.descriptor_pool, nullptr);
    if (gpu.descriptor_layout) vkDestroyDescriptorSetLayout(device_, gpu.descriptor_layout, nullptr);
    for (auto sampler : gpu.samplers)
        if (sampler) vkDestroySampler(device_, sampler, nullptr);
    for (const auto& texture : gpu.textures) destroy_image(texture);
    for (const auto& texture : gpu.weather_seeds) destroy_image(texture);
    for (const auto& mesh : gpu.geometry) {
        destroy_buffer(mesh.vertices);
        destroy_buffer(mesh.indices);
    }
    if (gpu.mapping) vkUnmapMemory(device_, gpu.uniform.memory);
    destroy_buffer(gpu.uniform);
    gpu = {};
}
