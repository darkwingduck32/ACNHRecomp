"""Generate a private, observation-only ACNH 3.0.3 player overlay."""
import argparse
import json
from pathlib import Path
import shutil

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
DEFAULT_OUTPUT = ROOT / "private/native-terrain-bypass/repro"
BUILD_ID = "FF1D1C05670DB6021C85B624A710B963"
WORDS = {
    0x7A882C: 0xD63F0100,  # computes the pre-encoding terrain view
    0x1468A74: 0xF9402908,  # loads the scene owner
    0x1468A98: 0xF9402918,
    0x1468ADC: 0xA9002909,  # copies the author's first wave tuple
    0x1468AF8: 0xA900250A,  # copies the author's second wave tuple
    0x1468B04: 0xA900250A,  # copies the FieldWaveParam tuple
    0x146A724: 0xF9403D09,  # reads the scene DrumMgr before terrain enqueue
    0x146A728: 0xB4000469,
    0x146A72C: 0xBD403922,
    0x146AC2C: 0xF90007E8,  # producer's store
    0x146B1D4: 0x34000068,  # visibility branch
    0x146B1DC: 0x34FFFD28,
    0x146B1E0: 0xF9400BE8,  # accepted path
    0x146B260: 0xF9400A88,  # after any material tracker updates and binds
    0x146B2A0: 0xD63F0100,  # first ring alignment getter
    0x146B2B4: 0xD63F0100,  # second ring alignment getter
    0x146B320: 0xF9402108,  # preceding uniform call
    0x146B324: 0xD63F0100,
    0x146B3FC: 0xF9400108,  # selected CallCommands site
    0x146B400: 0xD63F0100,
    0x146B404: 0x17FFFF5E,
    0x1461B04: 0x9400255F,
    0x1461B1C: 0x94002559,
    0x1461B34: 0x94002553,
    0x374B940: 0xD63F0100,
    0x37E4634: 0x2D470801,
    0x37E5968: 0xBD409800,
    0x380E18C: 0xD61F00C0,  # tail called uniform import
    0x380E150: 0x52802000,  # ring alignment is 256 for the pinned field vtable
    0x380E154: 0xD65F03C0,
    0x386D42C: 0xD63F0100,  # parent invokes this pass
    0x3883AAC: 0xD63F0100,
    0x38A6974: 0x14017A5B,  # method branches to pass
    0x39052E0: 0xD103C3FF,
    0x3906340: 0xD65F03C0,
}


def verify(header, text):
    if header[:4] != b"NSO0" or header[0x40:0x50].hex().upper() != BUILD_ID:
        raise ValueError(f"Expected ACNH 3.0.3 NSO build ID {BUILD_ID}")
    for offset, expected in WORDS.items():
        text.seek(offset)
        if int.from_bytes(text.read(4), "little") != expected:
            raise ValueError(f"ACNH opcode differs at {offset:#x}")


def replace(text, old, new):
    if text.count(old) != 1:
        raise ValueError(f"Expected exactly one anchor {old!r}")
    return text.replace(old, new, 1)


def line(text, marker, transform):
    matches = [item for item in text.splitlines() if marker in item]
    if len(matches) != 1:
        raise ValueError(f"Expected exactly one line with {marker!r}")
    return replace(text, matches[0], transform(matches[0]))


def wrap_call(text):
    return line(text, "x30 = NXB + 0x146b404ull;", lambda item: replace(
        item, "nx::call(c, t);", "{ native_bypass::Call scope(c); nx::call(c, t); }"))


def preflight(text):
    branch = """\n        if (native_bypass::UpstreamPair pair; native_bypass::upstream_pair(c, t, x20, x28, pair)) {
            x0 = c.x[0] = pair.buffer;
            x1 = c.x[1] = 1;
            x2 = c.x[2] = pair.handle_address;
            x3 = c.x[3] = UINT32_MAX;
            x4 = c.x[4] = 192;
            c.x[6] = pair.uniform_thunk;
            x8 = pair.call_thunk;
            x9 = 0x260;
            x10 = pair.model_data;
            x11 = pair.entries;
            x12 = pair.entry_flags;
            x30 = NXB + 0x146b404ull;
            goto L_146B17C;
        }
        nx::call(c, t);
        """
    return line(text, "x30 = NXB + 0x146b328ull;", lambda item: replace(item, "nx::call(c, t);", branch))


def camera(text, function, hook):
    start = text.index(f"void main_{function}(nx::CPU& NX_RESTRICT c) {{")
    end = text.index("\n}", start)
    body = line(text[start:end], "// ret ", lambda item:
                "    if (native_bypass::hybrid_enabled() || native_bypass::depth_observation_enabled()) "
                f"native_capture::{hook}(x0, x1, c.x[30] - NXB);\n" + item)
    return text[:start] + body + text[end:]


def consumer(text, capture_raw=True, inject_producer=True):
    raw = "" if capture_raw else ", false"
    if inject_producer:
        text = line(text, "nx_hook(c, NXB + 0x146ac2cull)", lambda item:
                    f"    native_bypass::producer(x24, x8, x1, nx::ld<uint64_t>(x29 - 8), uint32_t(x5), x30 - NXB{raw});\n" + item)
    text = replace(text, "void main_0146B080(nx::CPU& NX_RESTRICT c) {",
                   "void main_0146B080(nx::CPU& NX_RESTRICT c) {\n"
                   f"    native_bypass::Consumer terrain_consumer(c.x[30] - NXB{raw});")
    text = replace(text, "\nL_146B1E0:;\n", "\nL_146B1E0:;\n"
                   "    terrain_consumer.accept(nx::ld<uint64_t>(x29 - 0x10), x19,\n"
                   "                            uint32_t(nx::ld<uint64_t>(x29 - 0x18)), x20);\n")
    text = replace(text, "\nL_146B260:;\n", "\nL_146B260:;\n"
                   "    if (native_bypass::trace_early_draw())\n"
                   "        native_bypass::observe_early_draw(x19, nx::ld<uint64_t>(x29 - 0x10));\n")
    return preflight(wrap_call(text))


def authored_world(text):
    return line(text, "if (x9 == 0) goto L_146A7B4;", lambda item:
                "    native_bypass::observe_drum_mgr(x9, x21, 0x146a728);\n" + item)


def recording(text):
    text = replace(text, "    bool visible_boundary = false;", "    bool visible_boundary = false;\n"
                   "    native_bypass::RecordState probe_state;")
    text = replace(text, "        cb->recording = std::make_shared<CmdList>();",
                   "        cb->recording = std::make_shared<CmdList>();\n"
                   "        cb->probe_state = {};")
    text = replace(text, "        list.swap(cb->recording);",
                   "        list.swap(cb->recording);\n        cb->probe_state = {};")
    old = "std::atomic<uint64_t> g_ends{0}, g_end_cmds{0}, g_calls{0}, g_no_cb{0};"
    text = replace(text, old, old + "\nstd::atomic<uint64_t> probe_physical{0}, probe_cuts{0};")
    text = replace(text, "    g_end_cmds += list->logical_size();",
                   "    g_end_cmds += list->logical_size();\n"
                   "    if (native_bypass::enabled()) probe_physical += list->cmds.size();")
    old = "        cmd.a[0] = as<uint64_t>(c.x[2])[k];\n        record(c.x[0], cmd);"
    text = replace(text, old, old.replace("        record(", "        native_bypass::mark(cmd, c);\n"
                                         "        native_bypass::observe_upstream_call(cmd);\n        record("))
    text = replace(text, "    record_impl(cpu.x[0], cmd, nullptr, 0, visible);",
                   "    native_bypass::observe_upstream_bind(cpu, cmd);\n"
                   "    native_bypass::observe_early_bind(cpu, cmd);\n"
                   "    native_bypass::observe_vertex_bank(cpu, cmd);\n"
                   "    record_impl(cpu.x[0], cmd, nullptr, 0, "
                   "visible || native_bypass::compact_uniform(cpu, cmd));")
    text = replace(text, "    flush_visible_bind(*cb);\n    if (visible) {",
                   "    if (visible) {\n        flush_visible_bind(*cb);")
    text = replace(text, "    append_command(*cb->recording, cmd);\n}\n\n}  // namespace",
                   "    if (native_bypass::diagnostic_cut(cmd, guest, cb->probe_state)) {\n"
                   "        visible_boundary(*cb);\n"
                   "        ++cb->recording->compacted_commands;\n"
                   "        ++probe_cuts;\n"
                   "        return;\n"
                   "    }\n"
                   "    if (cb->visible_bind && native_bypass::compact_member(cmd, *cb->recording,\n"
                   "                                       cb->pending_visible_address, cb->visible_boundary)) {\n"
                   "        cb->visible_bind = cb->visible_boundary = false;\n"
                   "        return;\n"
                   "    }\n"
                   "    flush_visible_bind(*cb);\n"
                   "    const auto recording_frame = native_bypass::recording_frame();\n"
                   "    if (native_bypass::present_trim_recording(recording_frame) ||\n"
                   "        (native_bypass::enabled() && recording_frame == native_bypass::sink().start))\n"
                   "        cb->probe_state.update(cmd, *cb->recording);\n"
                   "    native_bypass::append_hybrid_instance(cmd, *cb->recording);\n"
                   "    append_command(*cb->recording, cmd);\n"
                   "    if (native_bypass::tagged(cmd))\n"
                   "        native_bypass::recorded(cmd, guest, cb->recording->cmds.size() - 1);\n"
                   "}\n\n}  // namespace")
    text = replace(text, "    list->handle = h;", "    list->handle = h;\n"
                   "    if (native_bypass::in_window(native_bypass::frame()))\n"
                   "        native_bypass::sealed(*list, cb_guest);")
    anchor = "}  // namespace\n\nvoid record(uint64_t guest"
    text = replace(text, anchor,
                   "}  // namespace\n\n"
                   "void native_bypass_record_counters() {\n"
                   "    native_bypass::record_counters(g_ends.load(), g_end_cmds.load(), g_calls.load(), g_no_cb.load(),\n"
                   "                                          probe_physical.load(), probe_cuts.load());\n"
                   "}\n\nvoid record(uint64_t guest")
    return replace(text, "}  // namespace nx::nvn", """}  // namespace nx::nvn

bool native_bypass::record_upstream_pair(const UpstreamPair& pair) {
    using namespace nx::nvn;
    auto* buffer = get<CommandBuffer>(pair.buffer);
    if (!buffer) return false;
    std::lock_guard lock(buffer->lock);
    if (buffer->visible_bind) return false;

    LiveResource source;
    std::optional<uint32_t> mesh_slot;
    const auto& state = buffer->probe_state;
    const bool color = pending.selector == 0 && present_trim_expand_requested() && present_trim_recording(pending.frame) &&
                       !verified_base_0(pending.frame, {pending.manager, pending.node});
    if (color) {
        if (!state.target_is_main || !state.test_only_known || !program_is_main_color(state.program)) return false;
        mesh_slot = select_color_shape(pair, source);
        if (!mesh_slot) return false;
    } else if (pending.selector == 2 && upstream_catalog_enabled()) {
        if (!state.target_is_main || !state.depth_write_known || !program_is_main_depth(state.program)) return false;
        mesh_slot = select_depth_mesh(pair, source);
        if (!mesh_slot) return false;
    }

    const Accepted original = pending;
    Call call(pair.buffer, pair.handle_address, nx::kModuleBase + 0x146b404, 1, false);
    Cmd command{Cmd::CallList};
    command.a[0] = pair.child;
    command.a[7] = kTag;
    command.a[8] = call.sequence;
    if (mesh_slot) {
        command.a[5] = original.frame;
        command.a[6] = color ? kPresentTrimColor : kHybridDepth;
    } else {
        diagnostic_cut(command, pair.buffer, buffer->probe_state);
    }
    if (!compact_member(command, *buffer->recording, pair.uniform_address, buffer->visible_boundary,
                        mesh_slot ? &source.transform : nullptr, mesh_slot.value_or(0), true)) {
        pending = original;
        return false;
    }

    buffer->visible_boundary = false;
    ++g_calls;
    call.report();
    if (!in_window(original.frame)) return true;
    Row result{59, mesh_slot.value_or(0), original.frame, call.sequence, original.manager, original.node,
               original.pass, pair.buffer, pair.uniform_address};
    result.words[0] = uint32_t(original.state);
    result.words[1] = uint32_t(original.state >> 32);
    sink().add(result);
    return true;
}

void native_bypass::observe_upstream_shape(const UpstreamPair& pair, uint32_t guards) {
    using namespace nx::nvn;
    auto* buffer = get<CommandBuffer>(pair.buffer);
    if (!buffer) return;
    std::lock_guard lock(buffer->lock);
    const auto& state = buffer->probe_state;
    const bool color = pending.selector == 0 && present_trim_shape_probe() && present_trim_recording(pending.frame);
    if (!state.target_is_main || (color ? !state.test_only_known || !program_is_main_color(state.program)
                                       : !state.depth_write_known || !program_is_main_depth(state.program))) return;
    const auto list = peek_list(pair.child);
    if (!list || !indexed_leaf(*list)) return;
    const Cmd& leaf = list->cmds.front();
    IndexWitness witness;
    if (!index_witness(leaf, witness)) return;
    Row row{color ? 67u : 62u, 0, pending.frame, pending.manager, pending.node, pending.pass, pair.buffer, pair.child, list->epoch};
    row.words[0] = guards;
    row.words[1] = leaf.mask;
    row.words[2] = uint32_t(leaf.i[0]);
    auto save_word_pair = [&](unsigned at, U value) {
        row.words[at] = uint32_t(value);
        row.words[at + 1] = uint32_t(value >> 32);
    };
    save_word_pair(3, leaf.a[0]);
    save_word_pair(5, witness.archive_origin);
    save_word_pair(7, witness.offset);
    save_word_pair(9, witness.digest);
    save_word_pair(11, child_fingerprint(*list));
    std::array<uint32_t, 12> model{};
    const auto* stock_model = replay::guest_bytes(pair.uniform_address);
    if (stock_model && native_capture::read_metadata(model.data(), reinterpret_cast<U>(stock_model), sizeof model)) {
        row.words[13] = 1;
        std::copy(model.begin(), model.end(), row.words.begin() + 14);
    }
    sink().add(row);
}
""")


def replaying(text):
    text = '#include "../splice.h"\n#include "../present_trim.h"\n' + text
    text = replace(text, "    for (const Cmd& c : list.cmds) {",
                   "    native_hybrid::DepthObservation depth_observation;\n"
                   "    for (size_t cmd_index = 0; cmd_index < list.cmds.size(); ++cmd_index) {\n"
                   "        const Cmd& c = list.cmds[cmd_index];\n"
                   "        if (native_hybrid::first_member(list, cmd_index)) {\n"
                   "            cb = frame_cb(cb);\n"
                   "            if (const auto end = native_hybrid::try_span(cb, st, list, cmd_index)) {\n"
                   "                if (*end > cmd_index) replay_cmd(cb, st, list.cmds[*end - 1], list);\n"
                   "                cmd_index = *end;\n"
                   "                continue;\n"
                   "            }\n"
                   "        }")
    text = replace(text, "            const auto addresses = visible_addresses(list, c);",
                   "            const auto addresses = visible_addresses(list, c);\n"
                   "            if (native_bypass::compact_marker(c)) {\n"
                   "                cb = frame_cb(cb);\n"
                   "                auto* child = depth < 8 ? submit_command_list(call.a[0]) : nullptr;\n"
                   "                const bool catalog = native_bypass::upstream_catalog_enabled();\n"
                   "                const bool color = c.a[6] == native_bypass::kPresentTrimColor;\n"
                   "                const bool child_ok = child && (color ? native_bypass::guarded_color_leaf(*child, c.mask)\n"
                   "                        : catalog ? native_bypass::guarded_depth_leaf(*child, c.mask)\n"
                   "                                  : native_bypass::guarded_leaf(*child)) &&\n"
                   "                        child->epoch == c.a[4] &&\n"
                   "                        native_bypass::child_fingerprint(*child) == c.a[3];\n"
                   "                const bool skip = color\n"
                   "                    ? native_trim::try_span(st, list, c, child_ok)\n"
                   "                    : child_ok && bool(native_hybrid::try_span(cb, st, list, cmd_index));\n"
                   "                if (skip) {\n"
                   "                    replay_cmd(cb, st, visible_uniform(addresses.back()), list);\n"
                   "                    native_bypass::observe_upstream_replay_uniform(list, c, addresses.size() - 1,\n"
                   "                                                                  addresses.back(), true);\n"
                   "                    continue;\n"
                   "                }\n"
                   "                const bool measure_stock = color && native_trim::measure_fallback();\n"
                   "                const auto stock_start = measure_stock ? (*replay::g_stats).done : 0;\n"
                   "                const bool copied_before = native_hybrid::snapshot_catalog_fallback(cb, st, c, false);\n"
                   "                call.mask = 0;\n"
                   "                for (size_t index = 0; index < addresses.size(); ++index) {\n"
                   "                    const Cmd uniform = visible_uniform(addresses[index]);\n"
                   "                    before(uniform, depth);\n"
                   "                    replay_cmd(cb, st, uniform, list);\n"
                   "                    native_bypass::observe_upstream_replay_uniform(list, c, index, addresses[index], false);\n"
                   "                    before(call, depth);\n"
                   "                    if (depth >= 8) continue;\n"
                   "                    if (!child) {\n"
                   "                        missing_call(call.a[0]);\n"
                   "                        continue;\n"
                   "                    }\n"
                   "                    const auto entry = native_bypass::compact_entry(c, list, index);\n"
                   "                    call.a[7] = native_bypass::kTag;\n"
                   "                    call.a[8] = entry.sequence;\n"
                   "                    const auto probe = entry.sequence\n"
                   "                        ? native_bypass::replay_state(call, list, *child, st, depth)\n"
                   "                        : native_bypass::ReplayState{};\n"
                   "                    replay_list(cb, st, *child, depth + 1);\n"
                   "                    if (probe.row.a) native_bypass::replayed(probe);\n"
                   "                    cb = frame_cb(cb);\n"
                   "                }\n"
                   "                if (measure_stock) native_trim::note_fallback_draws((*replay::g_stats).done - stock_start);\n"
                   "                if (catalog && copied_before) {\n"
                   "                    const bool copied_after = native_hybrid::snapshot_catalog_fallback(cb, st, c, true);\n"
                   "                    native_bypass::sink().add(native_bypass::Row{63, c.mask, native_bypass::frame(),\n"
                   "                                c.a[8], list.handle, addresses.size(), copied_before, copied_after});\n"
                   "                }\n"
                   "                continue;\n"
                   "            }")
    old = "                    replay_list(cb, st, *l, depth + 1);"
    return replace(text, old,
                   "                    depth_observation.begin(cb, st, list, cmd_index);\n"
                   "                    const auto probe = native_bypass::tagged(c)\n"
                   "                        ? native_bypass::replay_state(c, list, *l, st, depth)\n"
                   "                        : native_bypass::ReplayState{};\n"
                   + old + "\n"
                   "                    if (probe.row.a) native_bypass::replayed(probe);\n"
                   "                    depth_observation.end(cb, st, cmd_index);")


def debug(text):
    anchor = "bool debug_snapshots_pending() {"
    return replace(text, anchor, """bool native_bypass_snapshot_depth(VkCommandBuffer cb, GpuImage& img, uint64_t tag) {
    if (!img.image || img.aspect != VK_IMAGE_ASPECT_DEPTH_BIT || img.format != VK_FORMAT_D32_SFLOAT ||
            img.layout == VK_IMAGE_LAYOUT_UNDEFINED || pass_open()) return false;
    Snap snap;
    snap.w = img.width;
    snap.h = img.height;
    snap.draw = tag;
    if (!make_scratch(snap.s, snap.w, snap.h)) {
        snap.s.destroy(vk_device());
        return false;
    }
    const VkImageLayout previous = img.layout;
    transition(cb, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    VkBufferImageCopy copy{};
    copy.imageSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1};
    copy.imageExtent = {snap.w, snap.h, 1};
    p_vkCmdCopyImageToBuffer(cb, img.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, snap.s.buffer, 1, &copy);
    transition(cb, img, previous);
    snap.raw_format = uint32_t(img.format);
    plat::make_dirs(plat::data_root() + "/frames");
    g_snaps.push_back(snap);
    return true;
}

""" + anchor)


def queue(text):
    old = "    g_frame++;"
    return replace(text, old,
                   "    if (native_bypass::in_window(native_bypass::frame()))\n"
                   "        native_bypass_record_counters();\n" + old)


def sources(root):
    game = root / "private/handoff-camera/gen/main"
    runtime = root / "private/handoff-camera/staged/runtime/src/nvn"
    render_pass = "void main_039052E0(nx::CPU& NX_RESTRICT c) {"
    changes = {
        game / "code_445.cpp": authored_world,
        game / "code_446.cpp": consumer,
        game / "code_1220.cpp": lambda t: camera(t, "037E4634", "look"),
        game / "code_1221.cpp": lambda t: camera(t, "037E5968", "project"),
        game / "code_1245.cpp": lambda t: replace(t, render_pass, render_pass + "\n"
                                                  "    native_bypass::Pass terrain_pass(c, NXB);"),
        runtime / "nvn_cmd.cpp": recording,
        runtime / "nvn_replay.cpp": replaying,
        runtime / "nvn_queue.cpp": queue,
        runtime / "nvn_debug.cpp": debug,
    }
    return {path.name: f'#include "../{header}"\n' + transform(path.read_text(encoding="utf-8"))
            for path, transform in changes.items()
            for header in ["native_bypass.h" if path.parent == game else "native_bypass_runtime.h"]}


def verify_game(game):
    with (game / "exefs/main").open("rb") as nso, (game / "analysis/main.bin").open("rb") as text:
        verify(nso.read(0x60), text)


def support_headers(game, output, generated, capture_header):
    from build_assets import generate_assets

    generated.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(capture_header, generated / "native_capture.h")
    (generated / "pins.h").write_text("\n".join(
        f"    {{0x{offset:x}ull, 0x{word:08x}u}}," for offset, word in WORDS.items()) + "\n", encoding="utf-8")
    for name in ("native_bypass.h", "native_bypass_runtime.h", "splice.h", "present_trim.h", "pass_source.h"):
        shutil.copyfile(HERE / name, output / name)
    shutil.copyfile(HERE.parent / "snapshot.h", generated / "snapshot.h")
    generate_assets(game, generated)


def generate(game, output):
    output = output.resolve()
    if not output.is_relative_to(ROOT / "private"):
        raise ValueError("Generated overlay output must be under private/")
    verify_game(game)
    files = sources(ROOT)
    generated = output / "generated"
    support_headers(game, output, generated, HERE.parent / "reference_capture/native_capture.h")
    mapping = {}
    for name, content in files.items():
        target = generated / name
        target.write_text(content, encoding="utf-8")
        if target.suffix == ".cpp":
            mapping[name] = str(target)
    (output / "mapping.json").write_text(json.dumps(mapping, indent=2) + "\n", encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game", type=Path, default=ROOT / "private/game")
    parser.add_argument("--output", type=Path, default=DEFAULT_OUTPUT)
    args = parser.parse_args()
    generate(args.game, args.output)


if __name__ == "__main__":
    main()
