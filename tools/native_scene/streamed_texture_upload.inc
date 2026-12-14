// Included from render.cpp inside native_scene.

bool OffscreenRenderer::Impl::poll_texture_upload() {
    if (!submitted_texture_slice_) return true;
    const auto status = vkWaitForFences(device_, 1, &texture_slice_fence_, VK_TRUE, 0);
    if (status == VK_TIMEOUT) return false;
    check(status, "poll streamed texture slice fence");
    const auto& key = *submitted_texture_slice_;
    const auto pending = pending_texture_uploads_.find(key);
    if (texture_slice_discard_ || streamed_texture_images_.contains(key)) {
        destroy_image(pending->second.image);
        pending_texture_uploads_.erase(pending);
    } else if (pending->second.complete) {
        const auto& image = pending->second;
        if (!staged_texture_images_.try_emplace(key, StagedTextureImage{image.image, image.bytes}).second)
            destroy_image(image.image);
        pending_texture_uploads_.erase(pending);
    }
    submitted_texture_slice_.reset();
    texture_slice_discard_ = false;
    return true;
}

size_t OffscreenRenderer::Impl::upload_texture_slice(const Texture& texture, const StreamedTextureKey& key,
                                                    size_t budget) {
    if (submitted_texture_slice_ || staged_texture_images_.contains(key)) return 0;
    if (key.width != texture.width || key.height != texture.height || key.lower_levels != texture.lower_mips.size() ||
        key.format != texture_format(texture))
        throw std::invalid_argument("streamed texture slice does not match the image key");
    const auto existing = pending_texture_uploads_.find(key);
    const uint32_t mip = existing != pending_texture_uploads_.end() ? existing->second.mip : 0;
    const uint32_t first_row = existing != pending_texture_uploads_.end() ? existing->second.row : 0;
    const auto batch = plan_texture_upload_batch(texture, mip, first_row, budget);
    if (!batch) return 0;

    if (!texture_slice_pool_) {
        VkCommandPool pool{};
        VkCommandBuffer commands{};
        VkFence fence{};
        try {
            const VkCommandPoolCreateInfo pool_info{.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                .flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT, .queueFamilyIndex = queue_family_};
            check(vkCreateCommandPool(device_, &pool_info, nullptr, &pool), "create streamed texture command pool");
            const VkCommandBufferAllocateInfo allocation{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                .commandPool = pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
            check(vkAllocateCommandBuffers(device_, &allocation, &commands), "allocate streamed texture commands");
            const VkFenceCreateInfo fence_info{.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
            check(vkCreateFence(device_, &fence_info, nullptr, &fence), "create streamed texture slice fence");
        } catch (...) {
            vkDestroyFence(device_, fence, nullptr);
            vkDestroyCommandPool(device_, pool, nullptr);
            throw;
        }
        texture_slice_pool_ = pool;
        texture_slice_commands_ = commands;
        texture_slice_fence_ = fence;
    }
    if (texture_slice_capacity_ < batch->byte_count) {
        const auto capacity = std::bit_ceil(batch->byte_count);
        Buffer replacement{};
        void* mapping{};
        try {
            create_buffer(replacement, capacity, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
            check(vkMapMemory(device_, replacement.memory, 0, capacity, 0, &mapping),
                  "map streamed texture staging buffer");
        } catch (...) {
            destroy_buffer(replacement);
            throw;
        }
        if (texture_slice_mapping_) vkUnmapMemory(device_, texture_slice_staging_.memory);
        destroy_buffer(texture_slice_staging_);
        texture_slice_staging_ = replacement;
        texture_slice_mapping_ = mapping;
        texture_slice_capacity_ = capacity;
    }

    const auto levels = 1u + static_cast<uint32_t>(texture.lower_mips.size());
    auto [slot, inserted] = pending_texture_uploads_.try_emplace(key);
    auto& pending = slot->second;
    if (inserted) {
        pending.bytes = texture_storage_bytes(texture);
        try {
            create_image(pending.image, key.format, texture_usage, VK_IMAGE_ASPECT_COLOR_BIT,
                         {texture.width, texture.height}, levels);
        } catch (...) {
            destroy_image(pending.image);
            pending_texture_uploads_.erase(slot);
            throw;
        }
    }
    auto* staging = static_cast<std::byte*>(texture_slice_mapping_);
    std::array<VkBufferImageCopy, std::tuple_size_v<decltype(batch->copies)>> regions{};
    for (uint32_t i = 0; i < batch->copy_count; ++i) {
        const auto& copy = batch->copies[i];
        const auto& rows = copy.rows;
        const auto& pixels = copy.mip ? texture.lower_mips[copy.mip - 1] : texture.rgba;
        std::memcpy(staging + copy.buffer_offset, pixels.data() + rows.source_offset, rows.byte_count);
        regions[i] = {.bufferOffset = copy.buffer_offset,
            .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, copy.mip, 0, 1},
            .imageOffset = {0, static_cast<int32_t>(rows.texel_y), 0},
            .imageExtent = {rows.texel_width, rows.texel_height, 1}};
    }

    const auto commands = texture_slice_commands_;
    check(vkResetCommandPool(device_, texture_slice_pool_, 0), "reset streamed texture command pool");
    const VkCommandBufferBeginInfo begin{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    check(vkBeginCommandBuffer(commands, &begin), "begin streamed texture slice");
    const auto image = pending.image.handle;
    const VkImageSubresourceRange whole_image{VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, 1};
    if (!mip && !first_row) {
        const VkImageMemoryBarrier ready_for_copy{.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
            .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = image, .subresourceRange = whole_image};
        vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             0, 0, nullptr, 0, nullptr, 1, &ready_for_copy);
    }
    vkCmdCopyBufferToImage(commands, texture_slice_staging_.handle, image,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, batch->copy_count, regions.data());

    if (batch->complete) {
        const VkImageMemoryBarrier ready_for_sampling{.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_SHADER_READ_BIT,
            .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, .newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = image, .subresourceRange = whole_image};
        vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                             0, 0, nullptr, 0, nullptr, 1, &ready_for_sampling);
    }
    check(vkEndCommandBuffer(commands), "end streamed texture slice");
    check(vkResetFences(device_, 1, &texture_slice_fence_), "reset streamed texture slice fence");
    const VkSubmitInfo submit{.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1,
        .pCommandBuffers = &commands};
    check(vkQueueSubmit(queue_, 1, &submit, texture_slice_fence_), "submit streamed texture slice");
    submitted_texture_slice_ = key;
    pending.complete = batch->complete;
    pending.mip = batch->next_mip;
    pending.row = batch->next_row;
    return batch->byte_count;
}

void OffscreenRenderer::Impl::discard_texture_uploads(std::optional<std::span<const StreamedTextureDigest>> digests) {
    const auto discard = [&](const StreamedTextureKey& key) {
        return !digests || std::ranges::find(*digests, key.digest) != digests->end();
    };
    std::erase_if(staged_texture_images_, [&](const auto& entry) {
        if (!discard(entry.first)) return false;
        destroy_image(entry.second.image);
        return true;
    });
    std::erase_if(pending_texture_uploads_, [&](const auto& entry) {
        if (!discard(entry.first)) return false;
        if (submitted_texture_slice_ == entry.first) {
            texture_slice_discard_ = true;
            return false;
        }
        destroy_image(entry.second.image);
        return true;
    });
    if (texture_slice_discard_) poll_texture_upload();
}

void OffscreenRenderer::Impl::destroy_texture_upload() {
    if (submitted_texture_slice_)
        vkWaitForFences(device_, 1, &texture_slice_fence_, VK_TRUE, UINT64_MAX);
    vkDestroyCommandPool(device_, texture_slice_pool_, nullptr);
    vkDestroyFence(device_, texture_slice_fence_, nullptr);
    if (texture_slice_mapping_) vkUnmapMemory(device_, texture_slice_staging_.memory);
    destroy_buffer(texture_slice_staging_);
    for (const auto& entry : staged_texture_images_) destroy_image(entry.second.image);
    for (const auto& entry : pending_texture_uploads_) destroy_image(entry.second.image);
}
