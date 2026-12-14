"""Generate a private HLE feedback observer for the pinned ACNH 3.0.3 desktop player."""
import argparse
from hashlib import sha256
import json
from pathlib import Path


HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
PRIVATE = ROOT / "private"
BUILD_ID = "FF1D1C05670DB6021C85B624A710B963"
WORDS = {
    0x249480: 0xF941FD08,
    0x37B8E30: 0x52800201,
    0x37B8E38: 0xD63F0100,
    0x37B8F54: 0x91004002,
    0x37B8F60: 0xD63F0100,
    0x37B9994: 0xF940CC01,
    0x37B99A8: 0xD63F0100,
    0x37B99C4: 0xD63F0100,
    0x389C660: 0xD63F0100,
    0x389C6FC: 0xD63F0100,
    0x3A03EC8: 0xD63F0100,
    0x3B0EFC8: 0xD63F0100,
    0x3B0EFE4: 0xD63F0100,
    0x37FB2A4: 0xD63F0100,
    0x37FB348: 0xD63F0100,
}


def verify_game(game):
    with (game / "exefs/main").open("rb") as source:
        header = source.read(0x60)
    if header[:4] != b"NSO0" or header[0x40:0x50].hex().upper() != BUILD_ID:
        raise ValueError(f"Expected ACNH 3.0.3 main build ID {BUILD_ID}")
    with (game / "analysis/main.bin").open("rb") as text:
        for offset, expected in WORDS.items():
            text.seek(offset)
            if int.from_bytes(text.read(4), "little") != expected:
                raise ValueError(f"Guest instruction differs at {offset:#x}")


def patch(text, anchor, replacement):
    if text.count(anchor) != 1:
        raise ValueError(f"Expected exactly one occurrence of {anchor!r}")
    return text.replace(anchor, replacement, 1)


def before(text, anchor, addition):
    return patch(text, anchor, addition + "\n" + anchor)


def after(text, anchor, addition):
    return patch(text, anchor, anchor + "\n" + addition)


def counter_record(text):
    text = before(text, "    Cmd cmd{Cmd::ReportCounter};",
                  '    native_feedback::event("counter_record", c.x[30], c.x[2], c.x[1], c.x[0]);')
    text = after(text, "    Cmd cmd{Cmd::ReportCounter};",
                 """    cmd.a[1] = c.x[30];
    cmd.a[2] = nx::g_frame.load(std::memory_order_relaxed);
    cmd.a[3] = c.x[0];""")
    return patch(text, "void GetTimestampInNanoseconds(CPU& c) { c.x[0] = c.x[1] ? ld<uint64_t>(c.x[1] + 8) : 0; }",
                 """void GetTimestampInNanoseconds(CPU& c) {
    c.x[0] = c.x[1] ? ld<uint64_t>(c.x[1] + 8) : 0;
    if (c.x[1])
        native_feedback::event("counter_read", c.x[30], c.x[1], c.x[0]);
}""")


def counter_write(text):
    return after(text, "                std::memcpy(p, v, sizeof v);",
                 """                if (native_feedback::enabled()) {
                    const auto* pool = pool_at_gpu(c.a[0], nullptr);
                    native_feedback::event("counter_write", c.a[1], uint64_t(p), c.a[0], c.n, v[0], v[1],
                                           pool ? pool->gpu : 0);
                    native_feedback::event("counter_origin", c.a[1], uint64_t(p), c.a[0], c.n, c.a[2], v[1], c.a[3]);
                }""")


def queues(text):
    text = after(text, '    tl("syncwait>");',
                 """    if (s && native_feedback::enabled())
        native_feedback::event("sync_wait", c.x[30], c.x[0], c.x[1], s->seq.load(),
                               s->job.load(), s->serial.load());""")
    text = after(text, "    uint64_t guest = c.x[1];  // the fence goes after the work queued so far: its serial is taken on the replay thread",
                 '    native_feedback::event("fence", c.x[30], c.x[0], guest, c.x[2], c.x[3]);')
    text = patch(text, "void QueueFinish(CPU&) {\n    wait_submits(submits_called(), kWaitFinish);",
                 """void QueueFinish(CPU& c) {
    const auto seq = submits_called();
    native_feedback::event("queue_finish", c.x[30], c.x[0], seq);
    wait_submits(seq, kWaitFinish);""")
    return before(text, "    if (c.x[2]) st<int32_t>(c.x[2], index);",
                  '    native_feedback::event("window_acquire", c.x[30], c.x[0], c.x[1], uint32_t(index));')


def objects(text):
    text = after(text, "    pool_register(&p);", '    native_feedback::event("pool_create", c.x[30], p.memory, p.size, p.gpu);')
    text = patch(text,
                 "    if (auto* p = get<MemoryPool>(c.x[0])) pool_unregister(p), command_memory_released(p->gpu, p->size), zero_copy_release(*p);",
                 """    if (auto* p = get<MemoryPool>(c.x[0])) {
        native_feedback::event("pool_finalize", c.x[30], p->memory, p->size, p->gpu);
        pool_unregister(p), command_memory_released(p->gpu, p->size), zero_copy_release(*p);
    }""")
    text = before(text, "    c.x[0] = p ? p->memory : 0;",
                  '    if (p) native_feedback::event("pool_map", c.x[30], p->memory, p->size, p->gpu, c.x[0]);')
    text = before(text, "    c.x[0] = b ? b->memory : 0;",
                  '    if (b) native_feedback::event("buffer_map", c.x[30], b->memory, b->size, b->gpu, c.x[0]);')
    text = patch(text, "void MemoryPoolInvalidateMappedRange(CPU&) {",
                 """void MemoryPoolInvalidateMappedRange(CPU& c) {
    if (native_feedback::enabled()) {
        const auto* pool = get<MemoryPool>(c.x[0]);
        native_feedback::event("pool_invalidate", c.x[30], c.x[0], c.x[1], c.x[2], pool ? pool->gpu : 0);
    }""")
    return patch(text, "void BufferInvalidateMappedRange(CPU&) {}",
                 """void BufferInvalidateMappedRange(CPU& c) {
    if (native_feedback::enabled()) {
        const auto* buffer = get<Buffer>(c.x[0]);
        native_feedback::event("buffer_invalidate", c.x[30], c.x[0], c.x[1], c.x[2], buffer ? buffer->gpu : 0);
    }
}""")


def copies(text):
    text = before(text, "    Cmd cmd{Cmd::CopyTextureToBuffer};",
                  """    native_feedback::event("texture_copy_record", c.x[30], c.x[4], c.x[1],
                           uint32_t(info.region.width), uint32_t(info.region.height), uint32_t(info.region.depth));""")
    return after(text, "        replay::separate_write_backs().push_back({u.ptr, const_cast<uint8_t*>(src), size, nullptr});",
                 """        native_feedback::event("texture_copy_queued", 0, uint64_t(src), size, address,
                               texture, uint32_t(w), uint32_t(h));""")


def jpeg(text):
    return after(text, "        const bool waited = nvn::cpu_read_after_write_backs(reinterpret_cast<const uint8_t*>(pixels), size);",
                 """        native_feedback::event("jpeg_handoff", c.x[30], pixels, size, uint32_t(width),
                               uint32_t(height), waited);""")


def album(text):
    return patch(text,
                 """    if (const uint64_t texture = texture_at_memory(data))
        nvn::album_capture(texture, stem);
    else
        nvn::screenshot_save_rgba(reinterpret_cast<const uint8_t*>(data), kWidth, kHeight, stem);""",
                 """    if (const uint64_t texture = texture_at_memory(data)) {
        native_feedback::event("album_texture", c.x[30], data, size, texture);
        nvn::album_capture(texture, stem);
    } else {
        native_feedback::event("album_cpu_pixels", c.x[30], data, size);
        nvn::screenshot_save_rgba(reinterpret_cast<const uint8_t*>(data), kWidth, kHeight, stem);
    }""")


def writebacks(text):
    text = after(text, "        std::memcpy(w.to, w.from, w.size);",
                 '        native_feedback::event("whole_writeback", 0, uint64_t(w.to), w.size, bool(w.before), native_feedback::slot);')
    text = after(text, "    const uint8_t* was = w.before->data();",
                 """    const bool observe = native_feedback::enabled();
    const bool observe_digest = observe && native_feedback::writeback_digest_enabled();
    native_feedback::WritebackDigest digest;
    uint64_t changed = 0, copied = 0;""")
    text = patch(text,
                 """        for (uint64_t b = k; b < k + 8; b += 4)
            if (std::memcmp(w.from + b, was + b, 4) != 0) std::memcpy(w.to + b, w.from + b, 4);""",
                 """        for (uint64_t b = k; b < k + 8; b += 4) {
            if (std::memcmp(w.from + b, was + b, 4) == 0) continue;
            std::memcpy(w.to + b, w.from + b, 4);
            if (observe) {
                copied += 4;
                for (uint64_t j = b; j < b + 4; ++j)
                    changed += w.from[j] != was[j];
                if (observe_digest) digest.add(b, w.from + b, 4);
            }
        }""")
    return patch(text, """    for (; k < w.size; k++)
        if (w.from[k] != was[k]) w.to[k] = w.from[k];""", """    for (; k < w.size; k++) {
        if (w.from[k] == was[k]) continue;
        w.to[k] = w.from[k];
        if (observe) ++changed, ++copied;
        if (observe_digest) digest.add(k, w.from + k, 1);
    }
    if (observe)
        native_feedback::event("compute_writeback", 0, uint64_t(w.to), w.size, changed, copied, native_feedback::slot);
    if (observe_digest)
        native_feedback::event("compute_writeback_digest", 0, uint64_t(w.to), w.size, changed, digest.value,
                               native_feedback::slot, copied);""")


def slots(text):
    return after(text, "void apply_write_backs(Slot& s) {", "    native_feedback::Slot feedback_slot(s.serial);")


def slots_with_compute(text):
    text = after(slots(text), 'VkCommandBuffer frame_begin(bool replay) {', '    native_feedback::pending_compute.clear();')
    return after(text, '    s.serial = ++g_submitted;', '    native_feedback::publish_compute_targets(s.serial);')


def writable_compute(text):
    return after(text, '                    bool written = storage(s, b, st, p, size);', '''                    if (written && p && size) {
                        const Range& r = (*g_state).storage[st][b.nvn.index];
                        native_feedback::compute_target(uint64_t(p), size, r.address, s->hash, b.binding);
                    }''')


def synchronous_compute(text):
    text = after(text, 'void draw_begin_submit() {', '    native_feedback::pending_compute.clear();')
    return before(text, '    for (const WriteBack& w : draw_take_write_backs()) {', '''    const bool observe_sync = !async_gpu() && native_feedback::enabled();
    native_feedback::Slot feedback_slot(observe_sync ? native_feedback::publish_sync_compute_targets()
                                                   : native_feedback::slot);''')

def sampled_inputs(text, *, graphics=False):
    anchor = '        ii.imageView = r.texture ? sampled_view(cb, r.texture, b->image, &r.view, &ii.imageLayout)'
    stage = ', uint32_t(s->stage)' if graphics else ''
    return before(text, anchor, f'''        native_feedback::SampleUse feedback_sample(
            s->stage == ShaderStage::Compute, s->hash, b->binding, r.texture, b->image.depth{stage});''')


def sampled_views(text):
    start = text.index('VkImageView sampled_view(')
    end = text.index('\n}', start)
    function = before(text[start:end], '    return v;', '''    if (native_feedback::active_sample) {
        const uint64_t image = uint64_t(img->image);
        native_feedback::sampled_image(image, uint32_t(img->format),
                                      uint64_t(vi.base_level) << 32 | vi.levels,
                                      uint64_t(vi.min_layer) << 32 | vi.layers, img->rendered);
        if (native_feedback::active_sample->compute) {
            if (const auto* object = get<Texture>(texture)) {
                const auto* pool = pool_at_gpu(object->gpu, nullptr);
                native_feedback::event("texture_storage", 0, texture, image,
                                       object->gpu, object->storage_size, pool ? pool->gpu : 0);
            }
        }
    }''')
    return text[:start] + function + text[end:]


def render_attachments(text):
    return before(text, '    (*g_rendering) = true;\n    (*g_pass_written) = cleared | fresh;',
                  '''    if (native_feedback::enabled()) {
        const auto target = [&](uint64_t texture, const GpuImage* image, bool depth_target, uint32_t index) {
            if (!image) return;
            const uint64_t handle = uint64_t(image->image);
            native_feedback::event("render_target", 0, texture, handle, uint32_t(image->format), depth_target,
                                   uint64_t(image->width) << 32 | image->height,
                                   uint64_t(t.views.level[index]) << 32 | t.views.layer[index]);
            if (const auto* object = get<Texture>(texture)) {
                const auto* pool = pool_at_gpu(object->gpu, nullptr);
                native_feedback::event("texture_storage", 0, texture, handle, object->gpu, object->storage_size,
                                       pool ? pool->gpu : 0);
            }
        };
        for (uint32_t i = 0; i < t.color_count; ++i)
            target(t.colors[i], (*g_pass_images)[i], false, i);
        target(t.depth, dimg, true, 8);
    }''')


def graphics_draws(text):
    start = text.index('bool draw_call(VkCommandBuffer cb, const Targets& t')
    end = text.index('\n}', start)
    draw = 'draw(cb, t, mode, indexed, c)'
    function = text[start:end]
    if function.count(draw) != 2:
        raise ValueError('Expected the two draw call paths')
    function = function.replace(draw, 'observed_draw()')
    function = before(function, '    if (!draw_timing()) return observed_draw();', f'''    const auto observed_draw = [&] {{
        native_feedback::DrawUse feedback;
        const bool drawn = {draw};
        if (drawn && feedback.count) {{
            if (feedback.overflow || !*g_rendering)
                native_feedback::event("graphics_read_limit");
            if (*g_rendering) {{
                const auto& pass = *g_pass;
                const auto publish = [&](uint32_t index) {{
                    if (const auto* image = (*g_pass_images)[index])
                        feedback.publish(uint64_t(image->image));
                }};
                for (uint32_t i = 0; i < pass.color_count; ++i)
                    if (pass.colors[i] && (*g_state).mask.mask[i]) publish(i);
                if (pass.depth && (*g_state).depth.depth_write) publish(8);
            }}
        }}
        return drawn;
    }};''')
    return text[:start] + function + text[end:]


SOURCES = {
    "nvn/nvn_state.cpp": ("7157508c8f22e89e5dcfb1bed49bfbf4d0a0516e5e5076ce6a622e23c8daea46", counter_record),
    "nvn/nvn_draw_state.cpp": ("6d66fd932fd159b7a460e8851a2da58cc0cfecddf41a2fc4ace4dc559cc186bb", counter_write),
    "nvn/nvn_queue.cpp": ("db659e5ac75388df447a4199796ba17740aa58990761114cd1a1572a05c9b7dc", queues),
    "nvn/nvn_objects.cpp": ("c9e47536d9766852f8224a84c0d1f800861d8d21c671d359fff340bd8e0aa1e1", objects),
    "nvn/nvn_copy.cpp": ("58c2fc59aaa69a45dccb143d07861c7a06eccce99ee30dc69e7f626c7c7e8f4c", copies),
    "nvn/nvn_written.cpp": ("3414aeade8886c703f3a51a22a096f6f520392294e4e25d1ff8b2cbb2a32a0e7", writebacks),
    "nvn/nvn_frames.cpp": ("7f06fe6688199885d04ffb8cdc666c9180f4f3c6a299a7d041b430c8b8cfb6bc", slots),
    "hle_jpeg.cpp": ("497eba05de2667ab81d3df5646c79561f49c8a2ed7b2a290c13be56c0ae6ee0d", jpeg),
    "hle_album.cpp": ("6148a0115455416cb5c8b415ae4923612f46e1fc47e66e8803441b71d3c7eb84", album),
}


def generate(game, runtime, output, *, compute_provenance=False, compute_images=False, graphics_images=False):
    verify_game(game)
    generated = {}
    sources = SOURCES
    if compute_provenance or compute_images or graphics_images:
        def descriptor_sets(text):
            if compute_provenance:
                text = writable_compute(text)
            return sampled_inputs(text, graphics=graphics_images) if compute_images or graphics_images else text
        sources = {**sources,
                   'nvn/nvn_sets.cpp': ('3cf1b4c716713a8cf0eb9e5bf7734561ba2e42bda614fd3fda02dcb5eaeb928e', descriptor_sets)}
    if compute_provenance:
        sources['nvn/nvn_frames.cpp'] = (SOURCES['nvn/nvn_frames.cpp'][0], slots_with_compute)
    if compute_images or graphics_images or compute_provenance:
        def draw_sources(text):
            if compute_provenance:
                text = synchronous_compute(text)
            if compute_images or graphics_images:
                text = render_attachments(text)
            return graphics_draws(text) if graphics_images else text
        sources.update({
            'nvn/nvn_draw.cpp': ('e5a8c724d82fd589e863e1e5168cf029ce6e7542409fbddce3fd3bb36ffffa1f', draw_sources),
        })
    if compute_images or graphics_images:
        sources['nvn/nvn_pipeline.cpp'] = ('135519dc7f91b4aee79546654e6124522e5a6db0f51a67223ff25914b1a38f54', sampled_views)
    for relative, (expected, transform) in sources.items():
        source = runtime / relative
        raw = source.read_bytes()
        if sha256(raw).hexdigest() != expected:
            raise ValueError(f"Pinned runtime source differs: {source}")
        generated[source.name] = '#include "feedback.h"\n' + transform(raw.decode("utf-8").replace("\r\n", "\n"))
    output.mkdir(parents=True, exist_ok=True)
    for name, text in generated.items():
        (output / name).write_text(text, encoding="utf-8", newline="\n")
    (output / "feedback.h").write_text((HERE / "feedback.h").read_text(encoding="utf-8"), encoding="utf-8")
    (output / "pins.h").write_text("".join(f"    {{0x{offset:x}, 0x{word:08x}}},\n"
                                           for offset, word in WORDS.items()), encoding="utf-8")
    (output / "mapping.json").write_text(json.dumps({name: str(output / name) for name in generated}, indent=2),
                                         encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game", default=PRIVATE / "game", type=Path)
    parser.add_argument("--runtime", default=PRIVATE / "handoff-camera/staged/runtime/src", type=Path)
    parser.add_argument("--output", default=PRIVATE / "native-render-feedback/generated", type=Path)
    parser.add_argument('--compute-provenance', action='store_true')
    parser.add_argument('--compute-images', action='store_true')
    parser.add_argument('--graphics-images', action='store_true')
    args = parser.parse_args()
    output = args.output.resolve()
    if not output.is_relative_to(PRIVATE / "native-render-feedback"):
        parser.error("choose an output under private/native-render-feedback")
    try:
        generate(args.game.resolve(), args.runtime.resolve(), output, compute_provenance=args.compute_provenance,
                 compute_images=args.compute_images, graphics_images=args.graphics_images)
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
