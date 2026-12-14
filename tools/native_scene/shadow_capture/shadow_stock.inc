// Included in nvn_draw.cpp after the replay state and texture lookups.
constexpr uint32_t shadow_extent = 1536;
constexpr size_t max_observed_casters = 1500;

struct ShadowPassStats {
    uint64_t frame{}, target{}, draws{}, rigid_draws{}, six_index_draws{}, unreadable{}, modeled{};
    std::array<std::pair<uint64_t, uint64_t>, 32> geometry{};
    size_t geometry_count{};
};
thread_local ShadowPassStats shadow_pass;

const Texture* observed_shadow_texture(const Targets& targets) {
    if (targets.color_count || !targets.depth || targets.views.level[8] || targets.views.layer[8]) return nullptr;
    const auto* texture = get<Texture>(targets.depth);
    if (!texture || texture->width != shadow_extent || texture->height != shadow_extent || texture->samples ||
        texture->format != 0x32 || (targets.views.format[8] && targets.views.format[8] != texture->format))
        return nullptr;
    return texture;
}

void observe_shadow_begin(const Targets& targets, const GpuImage* image, const VkRenderingAttachmentInfo& depth,
                          VkExtent2D extent, uint32_t cleared, uint32_t fresh) {
    using namespace native_capture;
    const U current = frame();
    if (!sink().range(current) || !image || image->format != VK_FORMAT_D16_UNORM ||
        extent.width != shadow_extent || extent.height != shadow_extent)
        return;
    const auto* texture = observed_shadow_texture(targets);
    if (!texture) return;
    shadow_pass = {};
    shadow_pass.frame = current;
    shadow_pass.target = targets.depth;
    Row row{native_shadow::row_kind, 4, current, targets.depth, U(uintptr_t(image->image)),
            U(uintptr_t(depth.imageView)), texture->gpu, texture->storage_size, texture->pool};
    row.words = {extent.width, extent.height, uint32_t(image->format), uint32_t(depth.loadOp), uint32_t(depth.storeOp),
                 cleared, fresh, targets.views.level[8], targets.views.layer[8]};
    std::memcpy(row.words.data() + 9, &depth.clearValue.depthStencil.depth, sizeof(float));
    sink().add(row);
}

void observe_shadow_end(const Targets& targets) {
    using namespace native_capture;
    if (shadow_pass.target && shadow_pass.target == targets.depth && sink().range(shadow_pass.frame)) {
        Row row{native_shadow::row_kind, 8, shadow_pass.frame, shadow_pass.target, shadow_pass.draws,
                shadow_pass.rigid_draws, shadow_pass.six_index_draws, shadow_pass.unreadable, shadow_pass.modeled};
        sink().add(row);
        shadow_pass.target = 0;
    }
}

bool shadow_cpu_uniform(void* result, const replay::Range& range, size_t offset, size_t size) {
    if (!range.address || offset > range.size || size > range.size - offset || offset > UINT64_MAX - range.address)
        return false;
    const auto* source = replay::guest_bytes(range.address + offset);
    return source && !written_overlaps(source, size) &&
           native_capture::read_metadata(result, reinterpret_cast<uintptr_t>(source), size);
}

void observe_shadow_positions(const Cmd& draw, const replay::State& state, uint64_t ordinal) {
    using namespace native_capture;
    if (state.attribs.empty() || draw.mask > 2) return;
    const auto& attribute = state.attribs[0];
    if (attribute.stream >= state.streams.size() || attribute.stream >= std::size(state.vertex_buffers)) return;
    const auto& stream = state.streams[attribute.stream];
    if (stream.divisor) return;
    const auto& buffer = state.vertex_buffers[attribute.stream];
    const std::pair key{draw.a[0], buffer.address};
    const auto previous = std::span(shadow_pass.geometry).first(shadow_pass.geometry_count);
    if (std::ranges::find(previous, key) != previous.end() || previous.size() == shadow_pass.geometry.size()) return;
    const auto format = vk_vertex_format(attribute.format);
    if (format != VK_FORMAT_R32G32B32_SFLOAT && format != VK_FORMAT_R16G16B16A16_SFLOAT) return;
    Row row{native_shadow::row_kind, 9, shadow_pass.frame, shadow_pass.target, draw.a[0], buffer.address, ordinal,
            uint32_t(format), stream.stride};
    const auto index_bytes = index_size(draw.mask);
    const replay::Range index{draw.a[0], uint64_t(index_bytes) * 6};
    const auto position_bytes = vk_block_bytes(format);
    row.words[0] = index_bytes;
    row.words[1] = position_bytes;
    if (!shadow_cpu_uniform(row.words.data() + 2, index, 0, index.size)) return;
    for (size_t corner = 0; corner < 4; ++corner) {
        if (!shadow_cpu_uniform(row.words.data() + 8 + 3 * corner, buffer,
                                attribute.offset + corner * stream.stride, position_bytes))
            return;
    }
    shadow_pass.geometry[shadow_pass.geometry_count++] = key;
    sink().add(row);
}

void observe_shadow_draw(const Targets& targets, bool indexed, const Cmd& command,
                         const ShaderInfo* vertex, const ShaderInfo* fragment,
                         const VkViewport& viewport, const VkRect2D& scissor) {
    using namespace native_capture;
    const U current = frame();
    if (!shadow_pass.target || shadow_pass.frame != current || shadow_pass.target != targets.depth ||
        !sink().range(current))
        return;
    ++shadow_pass.draws;
    if (!indexed || command.n != 4 || !vertex || !fragment ||
        vertex->hash != "5785f1109a687224" || fragment->hash != "9defa7b050d05f3b")
        return;

    ++shadow_pass.rigid_draws;
    const auto& state = *replay::g_state;
    const auto& uniform = state.uniforms[0][0]; // Maxwell c[3].
    const auto ordinal = (*replay::g_stats).total;
    if (command.i[0] == 6 && !command.i[1] && !command.i[2] && command.i[3] == 1) {
        ++shadow_pass.six_index_draws;
        if (shadow_pass.modeled < max_observed_casters) {
            Row model{native_shadow::row_kind, 7, current, targets.depth, state.program, uniform.address, ordinal,
                      command.a[0], state.uniforms[0][1].address};
            if (shadow_cpu_uniform(model.words.data(), state.uniforms[0][1], 0, 12 * sizeof(float)) &&
                shadow_cpu_uniform(model.words.data() + 12, state.uniforms[0][5], 0x2d0, 8 * sizeof(float))) {
                ++shadow_pass.modeled;
                sink().add(model);
                observe_shadow_positions(command, state, ordinal);
            } else {
                ++shadow_pass.unreadable;
            }
        }
    }
    Row camera{native_shadow::row_kind, 3, current, targets.depth, state.program, uniform.address,
               ordinal, command.a[0], uint32_t(command.i[0])};
    if (!shadow_cpu_uniform(camera.words.data(), uniform, 0, 12 * sizeof(float)) ||
        !shadow_cpu_uniform(camera.words.data() + 12, uniform, 0x70, 16 * sizeof(float)))
        return;
    camera.words[28] = state.depth.depth_func;
    camera.words[29] = uint32_t(state.depth.depth_test) | (state.depth.depth_write << 1) | (state.depth.stencil_test << 2);
    camera.words[30] = state.polygon.cull;
    camera.words[31] = state.polygon.front;

    Row raster{native_shadow::row_kind, 5, current, targets.depth, state.program, uniform.address, ordinal};
    std::memcpy(raster.words.data(), &viewport, sizeof(VkViewport));
    raster.words[6] = uint32_t(scissor.offset.x);
    raster.words[7] = uint32_t(scissor.offset.y);
    raster.words[8] = scissor.extent.width;
    raster.words[9] = scissor.extent.height;
    const float bias[3]{state.bias_units, state.bias_factor, state.bias_clamp};
    std::memcpy(raster.words.data() + 10, bias, sizeof bias);
    raster.words[13] = state.polygon.mode;
    raster.words[14] = state.polygon.offset_enables;
    raster.words[15] = uint32_t(state.depth_bounds) | (state.depth_clamp << 1) |
                       (state.alpha_to_coverage << 2) | (state.rasterizer_discard << 3);

    // For each frame emit only distinct camera/state pairs. Do not emit per-caster rows.
    struct Captured {
        U target, program;
        std::array<uint32_t, 32> camera, raster;
    };
    struct DrawLimit {
        U frame{};
        size_t count{};
        bool overflow{};
        std::array<Captured, 32> seen{};
    };
    static thread_local DrawLimit report;
    if (report.frame != current) {
        report.frame = current;
        report.count = 0;
        report.overflow = false;
    }
    for (size_t i = 0; i < report.count; ++i) {
        const auto& prior = report.seen[i];
        if (prior.target == targets.depth && prior.program == state.program &&
            prior.camera == camera.words && prior.raster == raster.words)
            return;
    }
    if (report.count == report.seen.size()) {
        if (!report.overflow) sink().add(Row{native_shadow::row_kind, 6, current, targets.depth});
        report.overflow = true;
        return;
    }
    report.seen[report.count++] = {targets.depth, state.program, camera.words, raster.words};
    sink().add(camera);
    sink().add(raster);
}
