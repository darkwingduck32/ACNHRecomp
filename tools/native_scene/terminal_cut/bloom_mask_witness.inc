// Included inside nvn_draw.cpp's anonymous namespace, after replay state is available.
constexpr uint32_t kBloomWidth = 320, kBloomHeight = 180;

bool bloom_mask_extent(const nx::nvn::Texture* t, unsigned width, unsigned height) {
    return t && t->width == width && t->height == height;
}

const uint8_t* bloom_mask_physical(uint64_t address, size_t size) {
    uint64_t offset = 0;
    const auto* pool = pool_at_gpu(address, &offset);
    if (!pool || !pool->memory || offset > pool->size || size > pool->size - offset)
        return nullptr;
    const auto* bytes = reinterpret_cast<const uint8_t*>(pool->memory + offset);
    return written_overlaps(bytes, size) ? nullptr : bytes;
}

void bloom_note_begin(const Targets& t, const VkRenderingAttachmentInfo* colors, const VkFormat* formats,
                      VkExtent2D extent, bool render_pass) {
    const auto frame = terminal_witness::frame();
    if (!terminal_witness::in_window(frame) || t.color_count != 2 || t.depth ||
        extent.width != kBloomWidth || extent.height != kBloomHeight ||
        formats[0] != VK_FORMAT_R16G16B16A16_SFLOAT || formats[1] != formats[0])
        return;
    using terminal_witness::Word;
    log("bloom-mask begin %llu %llx %llx %llx %llx %u %u %u %u %u",
        Word(frame), Word(t.colors[0]), Word(t.colors[1]), Word(uintptr_t(colors[0].imageView)),
        Word(uintptr_t(colors[1].imageView)), unsigned(colors[0].loadOp), unsigned(colors[1].loadOp),
        unsigned(colors[0].storeOp), unsigned(colors[1].storeOp), unsigned(render_pass));
}

void bloom_note_texture(uint64_t frame, unsigned role, uint64_t id, const Texture& texture, const GpuImage* image) {
    using terminal_witness::Word;
    const auto* pool = pool_at_gpu(texture.gpu, nullptr);
    log("bloom-mask texture %llu %u %llx %llx %llx %llx %llx %x %u %u %u %llu",
        Word(frame), role, Word(id), Word(image ? uintptr_t(image->image) : 0), Word(texture.gpu),
        Word(texture.storage_size), Word(pool ? pool->gpu : 0), texture.format, texture.width, texture.height,
        texture.levels, Word(image ? image->rendered_at : 0));
}

void bloom_note_geometry(uint64_t frame, const Cmd& c, const State& state) {
    if (c.mask > 2) return;
    const auto bytes = index_size(c.mask);
    const auto* indices = bloom_mask_physical(c.a[0], 3 * bytes);
    if (!indices) return;
    std::array<uint32_t, 3> vertex{};
    for (size_t k = 0; k < vertex.size(); ++k)
        std::memcpy(&vertex[k], indices + k * bytes, bytes);

    using terminal_witness::Word;
    log("bloom-mask indices %llu %u %u %u %u", Word(frame), c.mask, vertex[0], vertex[1], vertex[2]);
    for (uint32_t location = 0; location < 2 && location < state.attribs.size(); ++location) {
        const auto& a = state.attribs[location];
        if (a.stream >= state.streams.size() || a.stream >= std::size(state.vertex_buffers)) continue;
        const auto& b = state.vertex_buffers[a.stream];
        const auto& stream = state.streams[a.stream];
        const auto format = vk_vertex_format(a.format);
        if (format == VK_FORMAT_UNDEFINED || stream.divisor) continue;
        const auto size = vk_block_bytes(format);
        log("bloom-mask attribute %llu %u %u %u %u %u %llx %llu", Word(frame), location, a.format,
            unsigned(format), a.offset, stream.stride, Word(b.address), Word(b.size));
        for (size_t k = 0; k < vertex.size(); ++k) {
            std::array<uint32_t, 4> data{};
            const uint64_t offset = uint64_t(vertex[k]) * stream.stride + a.offset;
            if (!size || size > sizeof data || offset > b.size || size > b.size - offset ||
                offset > UINT64_MAX - b.address)
                continue;
            const auto* source = bloom_mask_physical(b.address + offset, size);
            if (!source) continue;
            std::memcpy(data.data(), source, size);
            log("bloom-mask vertex %llu %u %u %u %08x %08x %08x %08x", Word(frame), location,
                unsigned(k), unsigned(size), data[0], data[1], data[2], data[3]);
        }
    }
}

void bloom_mask_witness(const Targets& t, const Cmd& c, const ShaderInfo* vs, const ShaderInfo* fs,
                        const VkViewport& vp, const VkRect2D& sc, float ui_x) {
    const auto frame = terminal_witness::frame();
    if (!terminal_witness::in_window(frame) || parallel_replay_on() || replay_slot() ||
        c.n != 4 || c.i[0] != 3 || c.i[1] || c.i[2] || c.i[3] != 1 || t.color_count != 2 || t.depth ||
        !vs || !fs || vs->hash != "68690cfc323f4f76" || fs->hash != "874c2cc5e3170326")
        return;
    const auto* target0 = get<Texture>(t.colors[0]);
    const auto* target1 = get<Texture>(t.colors[1]);
    if (!bloom_mask_extent(target0, kBloomWidth, kBloomHeight) ||
        !bloom_mask_extent(target1, kBloomWidth, kBloomHeight))
        return;
    const auto& state = *g_state;
    using terminal_witness::Word;
    log("bloom-mask draw %llu %llu %llx %llx %llx %llu %u %u %u %u %u %u",
        Word(frame), Word(c.a[8]), Word(c.a[6]), Word(c.a[7]), Word(c.a[0]), Word(replay_tls().mark),
        t.views.level[0], t.views.layer[0], t.views.level[1], t.views.layer[1], t.views.format[0], t.views.format[1]);
    log("bloom-mask raster %llu %g %g %g %g %d %d %u %u %x %x %u %u %u %u %g %g %g %g",
        Word(frame), vp.x, vp.y, vp.width, vp.height, sc.offset.x, sc.offset.y, sc.extent.width,
        sc.extent.height, state.mask.mask[0], state.mask.mask[1], state.color.blend_enable[0],
        state.color.blend_enable[1], state.color.alpha_test, state.color.logic_op, vp.minDepth, vp.maxDepth,
        state.alpha_ref, ui_x);
    log("bloom-mask polygon %llu %u %u %u %u %u %u", Word(frame), state.polygon.cull, state.polygon.front,
        state.polygon.mode, state.polygon.offset_enables, unsigned(state.depth_clamp), unsigned(state.alpha_to_coverage));
    for (size_t i = 0; i < 2; ++i) {
        const auto& b = state.blend[i];
        log("bloom-mask blend %llu %u %u %u %u %u %u %u", Word(frame), unsigned(i), b.src_rgb, b.dst_rgb,
            b.src_a, b.dst_a, b.eq_rgb, b.eq_a);
    }
    log("bloom-mask blend-color %llu %g %g %g %g", Word(frame), state.blend_color[0], state.blend_color[1],
        state.blend_color[2], state.blend_color[3]);
    bloom_note_texture(frame, 0, t.colors[0], *target0, (*g_pass_images)[0]);
    bloom_note_texture(frame, 1, t.colors[1], *target1, (*g_pass_images)[1]);

    uint64_t source_id = 0;
    SamplerInfo sampler;
    ViewInfo view;
    texture_for(state.textures[1][0], source_id, sampler, &view);
    const auto* source = get<Texture>(source_id);
    if (!source) {
        log("bloom-mask no-source %llu", Word(frame));
        return;
    }
    bloom_note_texture(frame, 2, source_id, *source, source->image.get());
    log("bloom-mask sampler %llu %u %u %u %u %u %u %u %x %x %u %u %u %u %g %g %g %g %g %g %g %g",
        Word(frame), sampler.min_filter, sampler.mag_filter, sampler.wrap[0], sampler.wrap[1],
        view.base_level, view.levels, view.min_layer, view.format, view.swizzle, view.layers,
        sampler.compare_mode, sampler.compare_func, sampler.reduction, sampler.lod_min, sampler.lod_max,
        sampler.lod_bias, sampler.max_anisotropy, sampler.border[0], sampler.border[1], sampler.border[2], sampler.border[3]);
    bloom_note_geometry(frame, c, state);

    const auto& uniform = state.uniforms[1][0];
    std::array<uint32_t, 8> words{};
    const auto* data = uniform.size >= sizeof words ? bloom_mask_physical(uniform.address, sizeof words) : nullptr;
    if (!data) {
        log("bloom-mask no-uniform %llu", Word(frame));
        return;
    }
    std::memcpy(words.data(), data, sizeof words);
    log("bloom-mask uniform %llu %08x %08x %08x %08x %08x %08x %08x %08x",
        Word(frame), words[0], words[1], words[2], words[3], words[4], words[5], words[6], words[7]);
}
