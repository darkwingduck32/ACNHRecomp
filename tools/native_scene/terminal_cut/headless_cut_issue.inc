// Included beside draw_issue after the draw state is available.
namespace terminal_cut_checks {

using namespace nx::nvn::terminal_headless_cut;

static bool closed_features() {
    if (!setting("NX_HEADLESS", "1") || !setting("NX_LIVE", "0") ||
        !setting("NX_FRAMEGEN", "0") || !setting("NX_TERMINAL_CLOSED_INPUT", "1") ||
        !plat::headless() || plat::live_files() || plat::debug_files() || framegen_wanted() ||
        ffx_fg_on() || temporal_object_motion_on() || async_gpu() || debug_snapshots_pending() ||
        live_snapshot_seen.load(std::memory_order_acquire))
        return false;
    for (const char* flag : {"NX_PIPELINED", "NX_ASYNC_GPU", "NX_PRESENT_THREAD", "NX_REPLAY_THREAD",
                             "NX_PARALLEL_REPLAY", "NX_VK_DEFER", "NX_DRAW_MERGE", "NX_VISIBLE_GROUP"})
        if (!setting(flag, "0")) return false;
    for (const char* flag : {"NX_DUMP_FRAMES", "NX_DUMP_EVERY_S", "NX_DUMP_TEXTURES", "NX_DUMP_ON_TARGET",
                             "NX_DUMP_ON_FS", "NX_DUMP_DRAW_TEXTURES", "NX_PRESENT_TEST", "NX_PRESENT_TEST_ALL",
                             "NX_SNAP_DRAWS", "NX_SNAP_FS", "NX_SNAP_FOLLOW", "NX_SNAP_RAW", "NX_ZERO_DRAWS",
                             "NX_UI_OPEN", "NX_NATIVE_SCENE_PRESENT"})
        if (std::getenv(flag)) return false;
    for (const char* name : {"/snap_draws", "/dump_frames"}) {
        const auto path = plat::data_root() + name;
        if (FILE* file = plat::fopen_utf8(path, "rb")) {
            std::fclose(file);
            return false;
        }
    }
    return true;
}

static bool exact_raster(const VkViewport& vp, const VkRect2D& sc) {
    const auto& state = *g_state;
    return vp.x == 0 && vp.y == 600 && vp.width == 1067 && vp.height == -600 &&
        sc.offset.x == 0 && sc.offset.y == 0 && sc.extent.width == 1067 && sc.extent.height == 600 &&
        state.mask.mask[0] == 0xf && !state.color.blend_enable[0] &&
        state.color.alpha_test == 8 && state.color.logic_op == 3 && state.polygon.cull == 2 &&
        !state.depth.depth_write && !state.depth.stencil_test;
}

static bool exact_sample(uint64_t* sampled = nullptr) {
    uint64_t guest = 0;
    SamplerInfo sampler;
    ViewInfo view;
    texture_for((*g_state).textures[1][0], guest, sampler, &view);
    const auto* source = get<Texture>(guest);
    if (!source || !source->image || source->window || source->format != 0x3d ||
        source->width != 1280 || source->height != 720 || !source->storage_size ||
        source->image->levels != 1 || source->image->layers != 1 ||
        view.base_level || view.min_layer || view.levels > 1 || view.layers > 1 ||
        (view.format && view.format != source->format) || sampler.min_filter != 5 ||
        sampler.mag_filter != 1 || sampler.wrap[0] != 7 || sampler.wrap[1] != 7 || sampler.compare_mode)
        return false;
    for (const auto& slice : acquired.textures) {
        const auto gpu_lo = std::min(source->gpu, slice.gpu);
        const auto gpu_hi = std::max(source->gpu, slice.gpu);
        const auto lower_size = source->gpu < slice.gpu ? source->storage_size : slice_size;
        if (gpu_hi - gpu_lo < lower_size ||
            (slice.object->image && source->image->image == slice.object->image->image))
            return false;
    }
    if (sampled) *sampled = guest;
    return true;
}

static bool exact_attachment(const GpuImage* image, uint32_t view) {
    return image && image->image && image->format == VK_FORMAT_R8G8B8A8_UNORM &&
        image->aspect == VK_IMAGE_ASPECT_COLOR_BIT && view_format(*image, view) == VK_FORMAT_R8G8B8A8_SRGB &&
        image->width == 1600 && image->height == 900 && image->levels == 1 && image->layers == 1;
}

}  // namespace terminal_cut_checks

static bool terminal_cut_issue(const Targets& targets, const Cmd& command,
                               const ShaderInfo* vs, const ShaderInfo* fs,
                               const VkViewport& vp, const VkRect2D& sc) {
    using namespace nx::nvn::terminal_headless_cut;
    if (command.a[6] != 0x384a400 || (!active() && !forced())) return false;
    const auto frame = terminal_witness::frame();
    if (!in_scope(frame)) return false;
    const auto decide = [&](const char* reason, bool skip = false) {
        log("terminal-cut %llu %s %llu %s", Word(frame), skip ? "skip" : "stock", Word(frame - 1), reason);
        return skip;
    };
    const auto* image = (*g_pass_images)[0];
    log("terminal-cut-state %llu %u %u %x %x %u %u %u %g %g", Word(frame),
        command.mask, targets.color_count, targets.views.format[0],
        image ? uint32_t(view_format(*image, targets.views.format[0])) : 0,
        unsigned(*g_rendering), unsigned(targets_same(*g_pass, targets)),
        (*g_state).depth.stencil_test, vp.minDepth, vp.maxDepth);
    if (forced()) return decide("forced");
    if (!terminal_cut_checks::closed_features()) return decide("features");
    if (!source_sent(frame - 1)) return decide("predecessor");
    if (recording_enabled() && command.a[3] != recording_tag)
        return decide("record");
    if (retirement_enabled()) return decide("retire");
    if (!terminal_witness::in_window(frame) || command.a[8] != frame ||
        !command.a[7] || !command.a[0] || command.op != Cmd::DrawElements || command.n != 4 ||
        command.mask > 2 || command.i[0] != 6 || command.i[1] || command.i[2] || command.i[3] != 1 ||
        !vs || vs->hash != "b157817611dd7497" || !fs || fs->hash != "926c63b0b9b0a7b6")
        return decide("command");
    if (targets.color_count != 1 || targets.depth || targets.views.level[0] || targets.views.layer[0] ||
        targets.views.format[0] != 0x38 ||
        !*g_rendering || !targets_same(*g_pass, targets))
        return decide("pass");
    if (!terminal_cut_checks::exact_raster(vp, sc)) return decide("raster");
    std::lock_guard lock(admission_lock);
    if (!matches_acquire(frame, targets.colors[0])) return decide("acquisition");
    const auto* object = acquired.textures[size_t(acquired.slot)].object;
    if (object->image.get() != image || (*g_pass_images)[8] ||
        !terminal_cut_checks::exact_attachment(image, targets.views.format[0]))
        return decide("attachment");
    if (!terminal_cut_checks::exact_sample()) return decide("source");
    skipped_frame = frame;
    return decide("qualified", true);
}
