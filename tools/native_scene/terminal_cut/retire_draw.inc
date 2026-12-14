bool try_retire_terminal_draw(VkCommandBuffer cb, const Targets& targets, const Cmd& draw) {
    using namespace terminal_headless_cut;
    if (!active() || !retirement_enabled() || draw.a[3] != recording_tag) return false;
    const auto frame = terminal_witness::frame();
    const auto reject = [&](const char* reason) {
        log("terminal-retire-fallback %llu %s", Word(frame), reason);
        return false;
    };
    if (!in_scope(frame) || !source_sent(frame - 1) || !terminal_cut_checks::closed_features() ||
        *t_bail || gpu_profile_on() || gpu_checkpoints_on() || narrow_pass_barrier())
        return reject("features");
    for (const char* flag : {"NX_SWAP_FS", "NX_SKIP_FS", "NX_CHECK_VERTS", "NX_SNAP_FS_BEFORE", "NX_TRACE_DRAWS"})
        if (std::getenv(flag)) return reject("debug");

    const auto& state = *g_state;
    if (state.rasterizer_discard || !state.render_enable || targets.color_count != 1 || targets.depth ||
        targets.views.level[0] || targets.views.layer[0] || targets.views.format[0] != 0x38)
        return reject("targets");
    const auto* shaders = program_shaders(state.program);
    if (!shaders || shaders->size() != 2 || program_missing_stages(state.program)) return reject("program");
    const ShaderInfo* vs = nullptr;
    const ShaderInfo* fs = nullptr;
    unsigned samplers = 0;
    for (const auto* stage : *shaders) {
        if (stage->stage == ShaderStage::Vertex) vs = stage;
        if (stage->stage == ShaderStage::Fragment) fs = stage;
        for (const auto& binding : stage->refl.bindings) {
            if (binding.type == DescriptorType::UniformBuffer) continue;
            if (binding.type != DescriptorType::CombinedImageSampler || binding.count != 1 ||
                stage->stage != ShaderStage::Fragment || binding.nvn.source != NvnSource::SamplerBinding ||
                binding.nvn.index != 0 || ++samplers != 1)
                return reject("bindings");
        }
    }
    if (!vs || !fs || vs->hash != "b157817611dd7497" || fs->hash != "926c63b0b9b0a7b6" || samplers != 1)
        return reject("shaders");

    VkViewport viewport;
    VkRect2D scissor;
    UwTarget screen;
    {
        std::lock_guard lock(admission_lock);
        if (!matches_acquire(frame, targets.colors[0])) return reject("acquisition");
        const auto* target = acquired.textures[size_t(acquired.slot)].object;
        const auto* image = target->image.get();
        if (!terminal_cut_checks::exact_attachment(image, targets.views.format[0]) ||
            (!target->uw && target->base_w) || target->has_writes || (target->dirty && target->written_behind))
            return reject("attachment");
        if (image->uw && image->sx != image->sy) return reject("aspect");
        if (image->uw && image->sx != 1.0f) screen = {true, image->sx, image->sy};
        const auto previous_screen = *g_uw;
        const auto previous_extent = *g_pass_extent;
        *g_uw = screen;
        *g_pass_extent = {image->width, image->height};
        draw_viewport(0, vs, viewport, scissor);
        *g_uw = previous_screen;
        *g_pass_extent = previous_extent;
        if (!terminal_cut_checks::exact_raster(viewport, scissor) || viewport.minDepth != 0 || viewport.maxDepth != 1)
            return reject("raster");

        uint64_t sampled = 0;
        if (!terminal_cut_checks::exact_sample(&sampled) || !sampled_ready(sampled)) return reject("sample");
        auto* source = get<Texture>(sampled);
        if (clears_pending_image(source->image.get())) return reject("clear");
        source->last_sampled = submit_start_ns();
    }

    // Only the target pass and pending clears survive this terminal operation. No program layout,
    // descriptor, vertex/index staging, graphics pipeline, or draw setup is needed for its pixels.
    *g_uw = screen;
    if (*g_rendering && !targets_same(*g_pass, targets)) {
        (*g_stats).breaks_targets++;
        draw_end_rendering(cb, 1);
    }
    if (!*g_rendering) begin_rendering(cb, targets);
    const auto* image = (*g_pass_images)[0];
    if (!pass_open_on(targets) || !terminal_cut_checks::exact_attachment(image, targets.views.format[0]))
        return reject("pass");
    {
        std::lock_guard lock(admission_lock);
        if (!matches_acquire(frame, targets.colors[0]) || acquired.textures[size_t(acquired.slot)].object->image.get() != image)
            return reject("changed");
        skipped_frame = frame;
    }
    (*g_prep).valid = false;
    sets_keep_texture_set(VK_NULL_HANDLE);
    (*g_stats).total++;
    (*g_stats).done++;
    (*g_pass_written) |= 1;
    terminal_report_draw(targets, true, true, draw, vs, fs, viewport, scissor);
    log("terminal-cut-state %llu %u %u %x %x %u %u %u %g %g", Word(frame),
        draw.mask, targets.color_count, targets.views.format[0], uint32_t(view_format(*image, targets.views.format[0])),
        unsigned(*g_rendering), unsigned(targets_same(*g_pass, targets)), state.depth.stencil_test,
        viewport.minDepth, viewport.maxDepth);
    log("terminal-cut %llu skip %llu qualified", Word(frame), Word(frame - 1));
    log("terminal-retire %llu %llx %llx", Word(frame), Word(targets.colors[0]), Word(uintptr_t(image->image)));
    return true;
}
