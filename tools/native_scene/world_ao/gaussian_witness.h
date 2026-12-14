#pragma once

namespace native_ao {

inline void observe_gaussian(VkCommandBuffer cb, const Targets& t, const Cmd& c, const auto* vs,
                             const auto* fs, const VkViewport& vp, const VkRect2D& sc, bool emit) {
    static const bool enabled = std::getenv("NX_NATIVE_WORLD_AO_GAUSSIAN_WITNESS") != nullptr;
    if (!enabled || !emit || !vs || !fs || (*t_parallel_worker) || !replay_window(native_capture::frame()) ||
            t.color_count != 1 || t.depth || !quad(c)) return;
    auto& proof = replay_proof();
    if (!proof.before_filter) return;
    const auto stage = gaussian_axis(proof.color, proof.scratch, t.colors[0], vs->hash, fs->hash);
    if (!stage) return;
    const bool horizontal = *stage == GaussianAxis::horizontal;
    const auto& textures = *replay::g_textures;
    const U source = horizontal ? proof.color : proof.scratch;
    if (textures.resolved.size() != 1 || textures.handles.size() != 1 || textures.resolved.front().texture != source)
        return;
    const auto& binding = textures.resolved.front();
    const auto* source_texture = get<Texture>(source);
    const auto* source_image = image_of(source);
    auto* output = image_of(t.colors[0]);
    if (!source_texture || !attachment(source_image, color_format) || !attachment(output, color_format)) return;

    const U now = native_capture::frame();
    const U axis = U(*stage);
    const auto& state = *replay::g_state;
    native_capture::Row sample{83, 11, now, axis, source, t.colors[0], textures.handles.front(),
                               source_texture->format, U(output->format)};
    static_assert(sizeof(SamplerInfo) == 64 && sizeof(ViewInfo) == 24);
    std::memcpy(sample.words.data(), &binding.sampler, sizeof binding.sampler);
    std::memcpy(sample.words.data() + 16, &binding.view, sizeof binding.view);
    std::memcpy(sample.words.data() + 22, source_texture->swizzle, sizeof source_texture->swizzle);
    sample.words[23] = source_texture->pool_swizzle.load();
    sample.words[24] = source_texture->levels;
    sample.words[25] = source_image->layers;
    sample.words[26] = source_texture->samples;
    sample.words[27] = state.mask.mask[0];
    sample.words[28] = uint32_t(state.color.blend_enable[0]) | (uint32_t(state.depth.depth_test) << 1) |
                       (uint32_t(state.depth.depth_write) << 2) | (uint32_t(state.depth.stencil_test) << 3);
    sample.words[29] = t.views.format[0];
    sample.words[30] = uint32_t(t.views.level[0]) | (uint32_t(t.views.layer[0]) << 16);
    sample.words[31] = state.color.logic_op;

    native_capture::Row geometry{83, 12, now, axis, U(uint32_t(sc.offset.x)), U(uint32_t(sc.offset.y)),
                                 sc.extent.width, sc.extent.height, c.a[0]};
    if (!stock_block(geometry.words.data(), 0, 0, 0, 80) || vs->constants.size() != 8 || fs->constants.size() != 12)
        return;
    std::memcpy(geometry.words.data() + 20, vs->constants.data(), 8);
    std::memcpy(geometry.words.data() + 22, fs->constants.data(), 12);
    std::memcpy(geometry.words.data() + 25, &vp, sizeof vp);
    if (!state.streams.empty()) geometry.words[31] = state.streams.front().stride;
    native_capture::sink().add(sample);
    native_capture::sink().add(geometry);
    if (!state.attribs.empty()) {
        const auto& attrib = state.attribs.front();
        if (attrib.stream < state.streams.size() && attrib.stream < std::size(state.vertex_buffers)) {
            const uint32_t stride = state.streams[attrib.stream].stride;
            const auto& buffer = state.vertex_buffers[attrib.stream];
            const auto* bytes = replay::guest_bytes(buffer.address);
            native_capture::Row vertices{83, 13, now, axis, stride, attrib.format, attrib.offset, attrib.stream,
                                          stock_index_digest(c.a[0])};
            if (stride && stride <= sizeof vertices.words / 4 && 4 * stride <= buffer.size && bytes &&
                    native_capture::read_metadata(vertices.words.data(), reinterpret_cast<U>(bytes), 4 * stride))
                native_capture::sink().add(vertices);
        }
    }
    if (horizontal) {
        draw_end_rendering(cb, 6);
        debug_snapshot(cb, *output, snapshot_tag(now, 7));
    }
}

}  // namespace native_ao
