namespace {

struct alignas(16) ParkGrassMaterialConstants {
    std::array<std::array<float, 4>, 2> uv;
    std::array<float, 4> edge, response, specular;
};

static_assert(sizeof(ParkGrassMaterialConstants) == 80);

ParkGrassMaterialConstants park_grass_constants(const ParkGrassMaterial& grass) {
    return {grass.uv_transform,
            {grass.edge_exponent, grass.normal_bias, grass.edge_width, grass.edge_specular_width},
            {grass.dielectric_f0, grass.metalness, grass.environment_response, grass.inside_ao_multiply},
            {grass.edge_specular_intensity, 0.f, 0.f, 0.f}};
}

VkDeviceSize park_grass_material_stride(VkDeviceSize alignment) {
    alignment = std::max<VkDeviceSize>(alignment, 1);
    return (sizeof(ParkGrassMaterialConstants) + alignment - 1) / alignment * alignment;
}

bool valid_park_grass(const Mesh& mesh, std::span<const Texture> textures) {
    if (mesh.texture || mesh.alpha_cutoff || mesh.alpha_blend || !mesh.front_faces_only || mesh.joint_count ||
        mesh.water != WaterSurface::none || mesh.water_mask || mesh.grass || mesh.foliage || mesh.emissive ||
        mesh.surface_emission || mesh.resident_face || mesh.soft_depth || mesh.house_window || mesh.room_environment ||
        mesh.furnishing_water || mesh.museum_water || mesh.seabed || mesh.wisp || mesh.park_surface ||
        mesh.surface_normals.size() != mesh.positions.size() || !valid_surface_basis(mesh) ||
        !std::ranges::all_of(mesh.surface_normals, [](const auto& n) {
            return finite(n) && n[0] * n[0] + n[1] * n[1] + n[2] * n[2] > 1.e-8f;
        })) return false;
    const auto& grass = *mesh.park_grass;
    const auto slots = std::array{grass.normal, grass.mix, grass.gradation, grass.edge_gradation};
    if (std::ranges::any_of(slots, [&](uint32_t slot) { return slot >= textures.size(); })) return false;
    const auto& normal = textures[grass.normal];
    const auto& mix = textures[grass.mix];
    const auto valid_palette = [&](uint32_t slot) {
        return textures[slot].srgb && textures[slot].clamp && !textures[slot].repeat_v &&
               !texture_block_bytes(textures[slot]);
    };
    const auto unit = [](float value) { return value >= 0.f && value <= 1.f; };
    const auto exponent = [](float value) { return value > 0.f && value <= 16.f; };
    return normal.bc5_signed && !normal.clamp && !normal.clamp_v &&
           mix.bc7 && !mix.srgb && !mix.clamp && !mix.clamp_v &&
           valid_palette(grass.gradation) && valid_palette(grass.edge_gradation) &&
           std::ranges::all_of(grass.uv_transform, finite<4>) && std::isfinite(grass.environment_response) &&
           exponent(grass.edge_exponent) && exponent(grass.edge_width) && exponent(grass.edge_specular_width) &&
           unit(grass.normal_bias) && unit(grass.dielectric_f0) && unit(grass.metalness) &&
           unit(grass.inside_ao_multiply) && unit(grass.edge_specular_intensity);
}

}  // namespace

void OffscreenRenderer::Impl::create_park_grass_resources() {
    constexpr auto both = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    constexpr auto sampled = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    constexpr auto fragment = VK_SHADER_STAGE_FRAGMENT_BIT;
    const std::array bindings{
        VkDescriptorSetLayoutBinding{0, sampled, 1, fragment}, VkDescriptorSetLayoutBinding{1, sampled, 1, fragment},
        VkDescriptorSetLayoutBinding{2, sampled, 1, fragment}, VkDescriptorSetLayoutBinding{3, sampled, 1, fragment},
        VkDescriptorSetLayoutBinding{4, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, both}};
    const VkDescriptorSetLayoutCreateInfo layout{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = static_cast<uint32_t>(bindings.size()), .pBindings = bindings.data()};
    check(vkCreateDescriptorSetLayout(device_, &layout, nullptr, &park_grass_material_layout_),
          "create greenhouse grass material layout");
    if (!indoor_surface_layout_) create_indoor_surface_scene();
}

void OffscreenRenderer::Impl::append_park_grass_materials(std::span<MeshOffsets> meshes,
                                                         std::span<const Texture> textures,
                                                         uint32_t first_texture, uint32_t count) {
    const std::array sizes{VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, count * 4},
                           VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, count}};
    const VkDescriptorPoolCreateInfo pool{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = count,
        .poolSizeCount = static_cast<uint32_t>(sizes.size()), .pPoolSizes = sizes.data()};
    const std::vector layouts(count, park_grass_material_layout_);
    std::vector<VkDescriptorSet> sets(count);
    asset_descriptor_pools_.reserve(asset_descriptor_pools_.size() + 1);
    park_grass_material_buffers_.reserve(park_grass_material_buffers_.size() + 1);
    VkDescriptorPool descriptor_pool{};
    Buffer constants;
    void* mapped = nullptr;
    const auto stride = park_grass_material_stride(properties_.limits.minUniformBufferOffsetAlignment);
    try {
        check(vkCreateDescriptorPool(device_, &pool, nullptr, &descriptor_pool), "vkCreateDescriptorPool (indoor Park grass)");
        const VkDescriptorSetAllocateInfo allocation{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool = descriptor_pool, .descriptorSetCount = count, .pSetLayouts = layouts.data()};
        check(vkAllocateDescriptorSets(device_, &allocation, sets.data()), "vkAllocateDescriptorSets (indoor Park grass)");
        create_buffer(constants, count * stride, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
        check(vkMapMemory(device_, constants.memory, 0, count * stride, 0, &mapped), "vkMapMemory (indoor Park grass)");
        uint32_t index = 0;
        for (auto& mesh : meshes) {
            if (!mesh.park_grass) continue;
            const auto& grass = *mesh.park_grass;
            const auto material = park_grass_constants(grass);
            const auto offset = index * stride;
            std::memcpy(static_cast<std::byte*>(mapped) + offset, &material, sizeof(material));
            const auto set = sets[index++];
            mesh.park_grass_set = set;
            const auto slots = std::array{grass.normal, grass.mix, grass.gradation, grass.edge_gradation};
            for (uint32_t binding = 0; binding < slots.size(); ++binding) {
                const auto slot = slots[binding];
                const auto& texture = textures[slot - first_texture];
                const auto sampler = texture.clamp && clamp_anisotropic_sampler_ ? clamp_anisotropic_sampler_ : sampler_for(texture);
                write_texture_descriptor(set, binding, slot, sampler);
            }
            const VkDescriptorBufferInfo info{constants.handle, offset, sizeof(material)};
            const VkWriteDescriptorSet write{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .dstSet = set, .dstBinding = 4, .descriptorCount = 1,
                .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, .pBufferInfo = &info};
            vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
        }
    } catch (...) {
        if (mapped) vkUnmapMemory(device_, constants.memory);
        destroy_buffer(constants);
        vkDestroyDescriptorPool(device_, descriptor_pool, nullptr);
        throw;
    }
    vkUnmapMemory(device_, constants.memory);
    asset_descriptor_pools_.push_back(descriptor_pool);
    park_grass_material_buffers_.push_back(constants);
    live_asset_bytes_ += count * stride;
}
