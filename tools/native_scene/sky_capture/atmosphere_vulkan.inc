// Included from render.cpp after OffscreenRenderer::Impl is defined.

void OffscreenRenderer::Impl::create_sky_resources() {
    constexpr VkFormat format = VK_FORMAT_R32G32B32A32_SFLOAT;
    constexpr auto usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    constexpr auto features = VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    VkFormatProperties support{};
    vkGetPhysicalDeviceFormatProperties(physical_, format, &support);
    uint32_t queue_count{};
    vkGetPhysicalDeviceQueueFamilyProperties(physical_, &queue_count, nullptr);
    std::vector<VkQueueFamilyProperties> queues(queue_count);
    vkGetPhysicalDeviceQueueFamilyProperties(physical_, &queue_count, queues.data());
    if ((support.optimalTilingFeatures & features) != features ||
        !(queues[queue_family_].queueFlags & VK_QUEUE_COMPUTE_BIT) ||
        !supports_image(physical_, format, usage, sky_atlas_extent_))
        throw std::runtime_error("no Vulkan support for the outdoor sky lookup");

    create_image(sky_atlas_, format, usage, VK_IMAGE_ASPECT_COLOR_BIT, sky_atlas_extent_);
    create_buffer(sky_uniform_, sizeof(SkyAtmosphereDraw), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
    check(vkMapMemory(device_, sky_uniform_.memory, 0, VK_WHOLE_SIZE, 0, &sky_mapping_),
          "vkMapMemory (sky constants)");
    VkSamplerCreateInfo sampler{.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
                                .magFilter = VK_FILTER_LINEAR,
                                .minFilter = VK_FILTER_LINEAR,
                                .addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT,
                                .addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT,
                                .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE};
    check(vkCreateSampler(device_, &sampler, nullptr, &sky_sampler_), "vkCreateSampler (sky)");
    const std::array bindings{
        VkDescriptorSetLayoutBinding{0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT},
        VkDescriptorSetLayoutBinding{1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
        VkDescriptorSetLayoutBinding{2, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
    };
    create_descriptor(bindings, sky_descriptor_layout_, sky_descriptor_pool_, sky_descriptor_);
    const VkDescriptorImageInfo storage{VK_NULL_HANDLE, sky_atlas_.view, VK_IMAGE_LAYOUT_GENERAL};
    const VkDescriptorImageInfo sampled{sky_sampler_, sky_atlas_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkDescriptorBufferInfo uniform{sky_uniform_.handle, 0, sizeof(SkyAtmosphereDraw)};
    const std::array writes{
        VkWriteDescriptorSet{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = sky_descriptor_,
                             .dstBinding = 0, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                             .pImageInfo = &storage},
        VkWriteDescriptorSet{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = sky_descriptor_,
                             .dstBinding = 1, .descriptorCount = 1,
                             .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &sampled},
        VkWriteDescriptorSet{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = sky_descriptor_,
                             .dstBinding = 2, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
                             .pBufferInfo = &uniform},
    };
    vkUpdateDescriptorSets(device_, static_cast<uint32_t>(writes.size()), writes.data(), 0, nullptr);

    const VkPushConstantRange parameters{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(SkyScatterParameters)};
    const VkPipelineLayoutCreateInfo layout{.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
                                           .setLayoutCount = 1, .pSetLayouts = &sky_descriptor_layout_,
                                           .pushConstantRangeCount = 1, .pPushConstantRanges = &parameters};
    check(vkCreatePipelineLayout(device_, &layout, nullptr, &sky_graphics_.layout), "vkCreatePipelineLayout (sky)");
    const auto module = create_shader(sky_display_atlas_spv);
    const VkComputePipelineCreateInfo compute{
        .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
        .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                  .module = module, .pName = "main"},
        .layout = sky_graphics_.layout,
    };
    const auto compute_status = vkCreateComputePipelines(device_, VK_NULL_HANDLE, 1, &compute, nullptr, &sky_compute_);
    vkDestroyShaderModule(device_, module, nullptr);
    check(compute_status, "vkCreateComputePipelines (sky lookup)");
    create_sky_display_pipeline();
}

void OffscreenRenderer::Impl::create_sky_display_pipeline() {
    sky_graphics_.vertex = create_shader(sky_atmosphere_vert_spv);
    sky_graphics_.fragment = create_shader(sky_atmosphere_frag_spv);
    std::array stages{
        VkPipelineShaderStageCreateInfo{.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                        .stage = VK_SHADER_STAGE_VERTEX_BIT,
                                        .module = sky_graphics_.vertex, .pName = "main"},
        VkPipelineShaderStageCreateInfo{.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                        .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
                                        .module = sky_graphics_.fragment, .pName = "main"},
    };
    const VkPipelineVertexInputStateCreateInfo vertex{.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    const VkPipelineInputAssemblyStateCreateInfo assembly{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
        .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
    };
    const VkViewport viewport{0, 0, float(extent_.width), float(extent_.height), 0, 1};
    const VkRect2D scissor{{0, 0}, extent_};
    const VkPipelineViewportStateCreateInfo viewport_state{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
        .viewportCount = 1, .pViewports = &viewport, .scissorCount = 1, .pScissors = &scissor,
    };
    const VkPipelineRasterizationStateCreateInfo raster{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
        .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_NONE, .lineWidth = 1.0f,
    };
    const VkPipelineMultisampleStateCreateInfo samples{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
        .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT,
    };
    const VkPipelineDepthStencilStateCreateInfo depth{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
        .depthTestEnable = VK_TRUE, .depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL,
    };
    const VkPipelineColorBlendAttachmentState attachment{
        .colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                          VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT,
    };
    const VkPipelineColorBlendStateCreateInfo blend{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
        .attachmentCount = 1, .pAttachments = &attachment,
    };
    VkGraphicsPipelineCreateInfo pipeline{
        .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
        .stageCount = static_cast<uint32_t>(stages.size()), .pStages = stages.data(),
        .pVertexInputState = &vertex, .pInputAssemblyState = &assembly, .pViewportState = &viewport_state,
        .pRasterizationState = &raster, .pMultisampleState = &samples,
        .pDepthStencilState = &depth, .pColorBlendState = &blend,
        .layout = sky_graphics_.layout, .renderPass = render_pass_,
    };
    check(vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &pipeline, nullptr, &sky_graphics_.handle),
          "vkCreateGraphicsPipelines (sky)");
    if (sky_tone_.pass) {
        stages[1].pSpecializationInfo = &linear_sky_stage;
        pipeline.pDepthStencilState = nullptr;
        pipeline.renderPass = sky_tone_.pass;
        check(vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &pipeline, nullptr, &sky_linear_),
              "vkCreateGraphicsPipelines (sky radiance)");
    }
}

void OffscreenRenderer::Impl::record_sky_atlas(const SkyScatterParameters& parameters) {
    if (sky_atlas_parameters_ == parameters) return;
    const bool previous = sky_atlas_parameters_.has_value();
    VkImageMemoryBarrier transition{
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .srcAccessMask = previous ? VkAccessFlags(VK_ACCESS_SHADER_READ_BIT) : 0u,
        .dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT,
        .oldLayout = previous ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
        .newLayout = VK_IMAGE_LAYOUT_GENERAL,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = sky_atlas_.handle,
        .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
    };
    vkCmdPipelineBarrier(commands_, previous ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                         VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &transition);
    vkCmdBindPipeline(commands_, VK_PIPELINE_BIND_POINT_COMPUTE, sky_compute_);
    vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_COMPUTE, sky_graphics_.layout, 0, 1,
                            &sky_descriptor_, 0, nullptr);
    vkCmdPushConstants(commands_, sky_graphics_.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(parameters), &parameters);
    vkCmdDispatch(commands_, sky_atlas_extent_.width / 8, sky_atlas_extent_.height / 8, 1);
    transition.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    transition.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    transition.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
    transition.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    vkCmdPipelineBarrier(commands_, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &transition);
}

void OffscreenRenderer::Impl::draw_sky(bool linear) {
    vkCmdBindPipeline(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, linear ? sky_linear_ : sky_graphics_.handle);
    vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, sky_graphics_.layout, 0, 1,
                            &sky_descriptor_, 0, nullptr);
    vkCmdDraw(commands_, 3, 1, 0, 0);
}

void OffscreenRenderer::Impl::destroy_sky_resources() {
    if (sky_mapping_) vkUnmapMemory(device_, sky_uniform_.memory);
    destroy_buffer(sky_uniform_);
    vkDestroyPipeline(device_, sky_compute_, nullptr);
    vkDestroyPipeline(device_, sky_linear_, nullptr);
    destroy_pipeline(sky_graphics_);
    vkDestroyDescriptorPool(device_, sky_descriptor_pool_, nullptr);
    vkDestroyDescriptorSetLayout(device_, sky_descriptor_layout_, nullptr);
    vkDestroySampler(device_, sky_sampler_, nullptr);
    destroy_image(sky_atlas_);
}
