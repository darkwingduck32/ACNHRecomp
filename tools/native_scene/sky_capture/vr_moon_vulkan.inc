// Included from render.cpp after OffscreenRenderer::Impl is defined.

struct VrMoonVertex {
    std::array<float, 3> position;
    std::array<float, 2> uv;
};

void OffscreenRenderer::Impl::register_vr_moon(const VrMoonAsset& asset) {
    auto& gpu = vr_moon_;
    if (gpu.pipeline.handle) throw std::logic_error("VRMoon is already registered");
    const auto& mesh = asset.mesh;
    if (mesh.positions.size() != 4 || mesh.texcoords.size() != 4 || mesh.indices.size() != 6 ||
        !std::ranges::all_of(mesh.indices, [](auto index) { return index < 4; }) ||
        !std::ranges::all_of(asset.texture_keys, [](auto key) { return key != 0; }))
        throw std::invalid_argument("invalid VRMoon quad or texture identities");

    std::array<VrMoonVertex, 4> vertices{};
    for (size_t index = 0; index < vertices.size(); ++index) {
        vertices[index] = {mesh.positions[index], mesh.texcoords[index]};
        if (!finite(vertices[index].position) || !finite(vertices[index].uv))
            throw std::invalid_argument("invalid VRMoon vertex");
    }
    VkDeviceSize texture_bytes{};
    for (size_t index = 0; index < asset.textures.size(); ++index) {
        const auto& texture = asset.textures[index];
        if (texture.width != 256 || texture.height != 256 || texture.lower_mips.size() != 8 ||
            texture.rgba.size() != texture_payload_bytes(texture) || !valid_texture_mips(texture) ||
            texture.srgb != (index == 0 || index == 2) || texture.bc5_signed)
            throw std::invalid_argument("invalid VRMoon texture");
        texture_bytes += texture_storage_bytes(texture);
    }

    wait_for_submission();
    check(vkResetCommandPool(device_, command_pool_, 0), "vkResetCommandPool (VRMoon)");
    try {
        upload_texture_images(asset.textures, gpu.textures, texture_bytes);
        const auto upload = [&](Buffer& buffer, std::span<const std::byte> bytes, VkBufferUsageFlags use) {
            create_buffer(buffer, bytes.size(), use);
            void* mapping{};
            check(vkMapMemory(device_, buffer.memory, 0, VK_WHOLE_SIZE, 0, &mapping), "vkMapMemory (VRMoon geometry)");
            std::memcpy(mapping, bytes.data(), bytes.size());
            vkUnmapMemory(device_, buffer.memory);
        };
        upload(gpu.vertices, std::as_bytes(std::span(vertices)), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
        upload(gpu.indices, std::as_bytes(std::span(mesh.indices)), VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
        create_buffer(gpu.uniform, sizeof(VrMoonDraw), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
        check(vkMapMemory(device_, gpu.uniform.memory, 0, VK_WHOLE_SIZE, 0, &gpu.mapping), "vkMapMemory (VRMoon constants)");

        const VkSamplerCreateInfo sampler{.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
            .magFilter = VK_FILTER_LINEAR, .minFilter = VK_FILTER_LINEAR, .mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR,
            .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
            .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .anisotropyEnable = sampler_anisotropy_,
            .maxAnisotropy = sampler_anisotropy_ ? std::min(4.f, properties_.limits.maxSamplerAnisotropy) : 1.f,
            .maxLod = VK_LOD_CLAMP_NONE};
        check(vkCreateSampler(device_, &sampler, nullptr, &gpu.sampler), "vkCreateSampler (VRMoon)");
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
        check(vkCreateDescriptorSetLayout(device_, &descriptor, nullptr, &gpu.layout),
              "vkCreateDescriptorSetLayout (VRMoon)");
        constexpr VkDescriptorPoolSize sizes[]{
            {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, vr_moon_phase_count},
            {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4 * vr_moon_phase_count},
        };
        const VkDescriptorPoolCreateInfo pool{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .maxSets = vr_moon_phase_count, .poolSizeCount = static_cast<uint32_t>(std::size(sizes)), .pPoolSizes = sizes};
        check(vkCreateDescriptorPool(device_, &pool, nullptr, &gpu.pool), "vkCreateDescriptorPool (VRMoon)");
        std::array<VkDescriptorSetLayout, vr_moon_phase_count> layouts;
        layouts.fill(gpu.layout);
        const VkDescriptorSetAllocateInfo allocate{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool = gpu.pool, .descriptorSetCount = vr_moon_phase_count, .pSetLayouts = layouts.data()};
        check(vkAllocateDescriptorSets(device_, &allocate, gpu.sets.data()), "vkAllocateDescriptorSets (VRMoon)");
        for (size_t phase = 0; phase < gpu.sets.size(); ++phase) {
            write_buffer_descriptor(gpu.sets[phase], VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, gpu.uniform, sizeof(VrMoonDraw));
            std::array<VkDescriptorImageInfo, 4> views{};
            std::array<VkWriteDescriptorSet, 4> writes{};
            for (uint32_t slot = 0; slot < views.size(); ++slot) {
                const auto texture = slot < vr_moon_fixed.size() ? slot : vr_moon_fixed.size() + phase;
                views[slot] = {gpu.sampler, gpu.textures[texture].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
                writes[slot] = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = gpu.sets[phase],
                    .dstBinding = slot + 1, .descriptorCount = 1,
                    .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &views[slot]};
            }
            vkUpdateDescriptorSets(device_, static_cast<uint32_t>(writes.size()), writes.data(), 0, nullptr);
        }
        create_vr_moon_pipeline();
        gpu.texture_keys = asset.texture_keys;
    } catch (...) {
        destroy_vr_moon();
        throw;
    }
}

void OffscreenRenderer::Impl::create_vr_moon_pipeline() {
    auto& gpu = vr_moon_;
    auto& program = gpu.pipeline;
    const VkPipelineLayoutCreateInfo layout{.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 1, .pSetLayouts = &gpu.layout};
    check(vkCreatePipelineLayout(device_, &layout, nullptr, &program.layout), "vkCreatePipelineLayout (VRMoon)");
    program.vertex = create_shader(vr_moon_vert_spv);
    program.fragment = create_shader(vr_moon_frag_spv);
    VkPipelineShaderStageCreateInfo stages[]{
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT,
         .module = program.vertex, .pName = "main"},
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
         .module = program.fragment, .pName = "main"},
    };
    constexpr VkVertexInputBindingDescription stream{0, sizeof(VrMoonVertex), VK_VERTEX_INPUT_RATE_VERTEX};
    constexpr VkVertexInputAttributeDescription attributes[]{
        {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(VrMoonVertex, position)},
        {1, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(VrMoonVertex, uv)},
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
        .dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO, .alphaBlendOp = VK_BLEND_OP_ADD,
        .colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT};
    const VkPipelineColorBlendStateCreateInfo blend{.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
        .attachmentCount = 1, .pAttachments = &attachment};
    VkGraphicsPipelineCreateInfo info{.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
        .stageCount = static_cast<uint32_t>(std::size(stages)), .pStages = stages,
        .pVertexInputState = &vertex, .pInputAssemblyState = &assembly, .pViewportState = &view,
        .pRasterizationState = &raster, .pMultisampleState = &sampling, .pDepthStencilState = &depth,
        .pColorBlendState = &blend, .layout = program.layout, .renderPass = render_pass_};
    check(vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &info, nullptr, &program.handle),
          "vkCreateGraphicsPipelines (VRMoon)");
    if (sky_tone_.pass) {
        stages[1].pSpecializationInfo = &linear_sky_stage;
        info.pDepthStencilState = nullptr;
        info.renderPass = sky_tone_.pass;
        check(vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &info, nullptr, &gpu.linear),
              "vkCreateGraphicsPipelines (VRMoon radiance)");
    }
}

void OffscreenRenderer::Impl::draw_vr_moon(size_t phase, bool linear) {
    const auto& gpu = vr_moon_;
    vkCmdBindPipeline(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, linear ? gpu.linear : gpu.pipeline.handle);
    vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, gpu.pipeline.layout, 0, 1,
                            &gpu.sets[phase], 0, nullptr);
    constexpr VkDeviceSize offset{};
    vkCmdBindVertexBuffers(commands_, 0, 1, &gpu.vertices.handle, &offset);
    vkCmdBindIndexBuffer(commands_, gpu.indices.handle, 0, VK_INDEX_TYPE_UINT32);
    vkCmdDrawIndexed(commands_, 6, 1, 0, 0, 0);
}

void OffscreenRenderer::Impl::destroy_vr_moon() {
    auto& gpu = vr_moon_;
    vkDestroyPipeline(device_, gpu.linear, nullptr);
    destroy_pipeline(gpu.pipeline);
    if (gpu.pool) vkDestroyDescriptorPool(device_, gpu.pool, nullptr);
    if (gpu.layout) vkDestroyDescriptorSetLayout(device_, gpu.layout, nullptr);
    vkDestroySampler(device_, gpu.sampler, nullptr);
    for (const auto& texture : gpu.textures) destroy_image(texture);
    destroy_buffer(gpu.vertices);
    destroy_buffer(gpu.indices);
    if (gpu.mapping) vkUnmapMemory(device_, gpu.uniform.memory);
    destroy_buffer(gpu.uniform);
    gpu = {};
}
