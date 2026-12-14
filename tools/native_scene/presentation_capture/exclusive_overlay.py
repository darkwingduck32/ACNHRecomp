"""Build an actual-game native-only source after the external view has a frame."""
from argparse import ArgumentParser
import json
from pathlib import Path

from ..reference_capture.overlay import in_function, insert, verify_inputs
from ..terminal_cut.headless_cut_overlay import includes_source
from ..terminal_cut.overlay import PRIVATE, rebase_includes
from ..terminal_cut.wave_ao_overlay import load_mapping
from ..tree_capture.overlay import check_words
from .accounting_overlay import patch_binds, patch_routes
from .terrain_staging import patch_terrain_capture, patch_terrain_enqueue


PARENT = PRIVATE / 'native-render-feedback/terminal-cut/replay-retire-v2'
HEADER = Path(__file__).with_name('exclusive_source.h').as_posix()
PLATFORM = PRIVATE / 'handoff-camera/staged/runtime/src/platform_sdl.cpp'
HID = PLATFORM.with_name('hle_hid.cpp')
NVN = PLATFORM.parent / 'nvn'
VIEWER_PAD = Path(__file__).with_name('viewer_pad.h').as_posix()
TITLE_SOURCE = Path(__file__).with_name('title_source.h').as_posix()
MANAGED_SESSION = Path(__file__).with_name('managed_session.h').as_posix()


def patch_title(text):
    dialogue = '    native_dialogue::observe(x19, NXB);'
    if dialogue in text:
        text = in_function(text, '0027D4C0', lambda body: insert(body, dialogue, '''
    if (native_scene::exclusive::from_launch()) {
        const auto frame = nx::g_frame.load(std::memory_order_relaxed);
        if (native_scene::exclusive::without_live_scene(frame) && native_dialogue::save_completion(x19, NXB))
            native_scene::exclusive::note_save_completion(frame);
    }''', after=True))
    observed = in_function(text, '0027D4C0', lambda body: insert(
        body, '// strb w8, [x19, #0x5c]', '    native_scene::exclusive::observe_title(x19, NXB);', after=True))
    return f'#include "{TITLE_SOURCE}"\n' + observed


def patch_publisher(text):
    text = insert(text, '#pragma once', f'#include "{HEADER}"', after=True)
    return insert(text, 'const bool sent = publisher->publish(frame, digest);', '''
        if (native_scene::exclusive::from_launch()) native_scene::exclusive::note_scene(frame.id);
        // A HUD-only packet leaves the title scene passes responsible for their CPU state.
        if (sent && !frame.hud_only) native_scene::exclusive::note_sent(frame.id);''', after=True)


def patch_logical_buffers(text):
    recording = '    std::shared_ptr<CmdList> recording = std::make_shared<CmdList>();'
    if text.count(recording) != 1:
        raise ValueError('expected one command buffer recording allocation')
    text = text.replace(recording, '''    std::shared_ptr<CmdList> recording = native_scene::exclusive::from_launch() ? nullptr : std::make_shared<CmdList>();
    size_t logical_commands = 0;
    size_t logical_size() const { return recording ? recording->logical_size() : logical_commands; }
    void omit(size_t count) {
        if (recording) recording->compacted_commands += count;
        else logical_commands += count;
        native_scene::exclusive::omitted += count;
    }''')
    text = insert(text, '#include <unordered_map>', '#include <utility>', after=True)
    text = text.replace('        cb->recording = std::make_shared<CmdList>();', '''        if (cb->recording) cb->recording = std::make_shared<CmdList>();
        else cb->logical_commands = 0;''')
    text = text.replace('        cb->command_memory = command_memory_address(c.x[1], c.x[2]);\n'
                        '        cb->command_pool = c.x[1];', '''        if (cb->recording) {
            cb->command_memory = command_memory_address(c.x[1], c.x[2]);
            cb->command_pool = c.x[1];
        }''')
    text = text.replace('cb->recording->logical_size()', 'cb->logical_size()')
    text = text.replace('    m.reserve(1 << 15);', '    if (!native_scene::exclusive::from_launch()) m.reserve(1 << 15);')
    text = insert(text, 'void CommandBufferEndRecording(CPU& c) {', '''
    if (native_scene::exclusive::from_launch()) {
        if (auto* cb = get<CommandBuffer>(c.x[0])) {
            std::lock_guard lk(cb->lock);
            const size_t count = std::exchange(cb->logical_commands, 0) + 1;
            cb->command_base = used(cb->command_size, cb->command_base, count, kCommandBytes);
            cb->control_base = used(cb->control_size, cb->control_base, count, kControlBytes);
            cb->visible_bind = cb->visible_boundary = false;
        }
        if (native_scene::exclusive::handle_free()) {
            ++native_scene::exclusive::retired_recording_ends;
            c.x[0] = 0;
            return;
        }
        ++native_scene::exclusive::logical_handles;
        c.x[0] = g_next_handle++;
        return;
    }''', after=True)
    for name in ('command_list', 'peek_list'):
        text = insert(text, f'{name}(uint64_t handle) {{', '''
    if (native_scene::exclusive::from_launch()) {
        native_scene::exclusive::unexpected_list_access();
        return {};
    }''', after=True)
    return insert(text, 'void command_memory_released(uint64_t gpu, uint64_t size) {',
                  '    if (native_scene::exclusive::from_launch()) return;', after=True)


def patch_commands(text):
    text = patch_logical_buffers(text)
    text = patch_routes(text, 'nvn_cmd.cpp')
    text = insert(text, 'void record(uint64_t guest, Cmd cmd, const void* blob, size_t size) {', '''
void account_commands(CPU& c, size_t count) {
    if (auto* cb = get<CommandBuffer>(c.x[0])) {
        std::lock_guard lk(cb->lock);
        cb->omit(count);
    }
}
''')
    # ClearColor already consumed the clear-on-bind marker and applied its omit filter.
    text = insert(text, '    Cmd cmd{Cmd::ClearColor};', '''
    if (native_scene::exclusive::account_only()) {
        account_command(c);
        return;
    }''')
    text = insert(text, '    Cmd cmd{Cmd::ClearDepthStencil};', '''
    if (native_scene::exclusive::account_only()) {
        take_bind_clear();
        account_command(c);
        return;
    }''')
    text = insert(text, 'void record_impl(uint64_t guest, Cmd cmd, const void* blob, size_t size, bool visible) {', '''
    if (native_scene::exclusive::account_only() && native_scene::exclusive::legacy_record_entries++ == 0)
        log("native-exclusive unexpected legacy record %u", unsigned(cmd.op));''', after=True)
    text = insert(text, 'void append_command(CmdList& list, Cmd cmd) {', '''
    if (native_scene::exclusive::active()) {
        native_scene::exclusive::stray_appends++;
        return;
    }''', after=True)
    text = insert(text, '    g_calls += n;', '''
    if (native_scene::exclusive::active()) {
        if (native_scene::exclusive::handle_free()) native_scene::exclusive::audit_empty_handles(c, "call");
        account_commands(c, n);
        return;
    }''')
    first = '    std::lock_guard lk(cb->lock);\n    flush_visible_bind(*cb);\n    if (visible) {'
    if text.count(first) != 1:
        raise ValueError('expected one guest recording implementation')
    text = text.replace(first, '''    std::lock_guard lk(cb->lock);
    if (native_scene::exclusive::active()) {
        cb->omit(1);
        return;
    }
    flush_visible_bind(*cb);
    if (visible) {''')
    end = '        flush_visible_bind(*cb);\n        size_t n = cb->logical_size()'
    if text.count(end) != 1:
        raise ValueError('expected guest command list finalization')
    return text.replace(end, '''        if (native_scene::exclusive::active()) {
            auto& list = *cb->recording;
            list.compacted_commands += list.cmds.size();
            list.cmds.clear();
            list.blobs.clear();
            list.calls.clear();
            list.visible_addresses.clear();
            list.scanned_size = list.own_dispatches = 0;
        } else {
            flush_visible_bind(*cb);
        }
        size_t n = cb->logical_size()''')


def patch_deadline_trace(text):
    record = '''void trace_native_deadline(uint64_t budget, uint64_t due, uint64_t ready, uint64_t released) {
    static FILE* trace = native_scene::exclusive::from_launch() &&
        native_scene::exclusive::setting("NX_NATIVE_SCENE_DEADLINES", "1") ?
        std::fopen("source-deadlines.bin", "wb") : nullptr;
    if (!trace) return;
    const uint64_t row[] = {g_frame.load(std::memory_order_relaxed), budget, due, ready, released};
    if (std::fwrite(row, sizeof row, 1, trace) != 1) return;
    if (row[0] % 60 == 0) std::fflush(trace);
}

'''
    text = insert(text, 'void pace_present(int interval) {', record)
    pacing_wait = '    if (next > now) plat::sleep_ns(next - now), now = plat::monotonic_ns();'
    text = insert(text, pacing_wait, '    const uint64_t ready = now;')
    next_deadline = '    next = (next > now || now - next < period ? next : now) + period;'
    return insert(text, next_deadline, '    trace_native_deadline(period, next, ready, now);')


def patch_queue(text):
    text = patch_deadline_trace(text)
    text = insert(text, 'void QueueSubmitCommands(CPU& c) {', '''
    if (native_scene::exclusive::from_launch()) {
        if (native_scene::exclusive::handle_free()) native_scene::exclusive::audit_empty_handles(c, "submit");
        else native_scene::exclusive::submitted_handles += uint32_t(c.x[1]);
        ++native_scene::exclusive::skipped_submits;
        return;
    }''', after=True)
    text = insert(text, 'void QueueFenceSync(CPU& c) {', '''
    if (native_scene::exclusive::from_launch()) {
        signal_sync(c.x[1]);
        return;
    }''', after=True)
    return insert(text, 'void QueueFinish(CPU& c) {',
                  '    if (native_scene::exclusive::from_launch()) return;', after=True)


def patch_counters(text):
    return insert(text, 'void ReportCounter(CPU& c) {', '''
    if (native_scene::exclusive::active()) {
        uint64_t offset = 0;
        const auto* pool = pool_at_gpu(c.x[2], &offset);
        if (const auto address = pool ? pool_host(*pool, offset) : 0) {
            const uint64_t value[] = {++native_scene::exclusive::report_serial, plat::monotonic_ns()};
            std::memcpy(reinterpret_cast<void*>(address), value, sizeof value);
            ++native_scene::exclusive::counters;
        } else {
            ++native_scene::exclusive::invalid_counters;
        }
        return;
    }''', after=True)


def patch_state(text):
    text = patch_routes(patch_counters(text), 'nvn_state.cpp')
    for name in ('record_native_wave', 'record_native_terminal'):
        entry = f'bool {name}(const CPU& cpu, uint64_t target) {{'
        if entry in text:
            text = insert(text, entry, '    if (native_scene::exclusive::account_only()) return false;', after=True)
    return text


def patch_gpu(text):
    text = insert(text, 'bool init() {', '''
    if (native_scene::exclusive::from_launch()) {
        log("native-exclusive unexpected Vulkan initialization");
        return false;
    }''', after=True)
    update = '    framegen_update();  // the settings screen'
    if text.count(update) != 1:
        raise ValueError('expected the guest present frame generation update')
    text = text.replace(update, '    if (!native_scene::exclusive::from_launch()) framegen_update();  // the settings screen')
    text = insert(text, '    drain_objects();  // under the GPU lock, as in gpu_submit', '''
    if (native_scene::exclusive::from_launch()) {
        const auto frame = nx::g_frame.load(std::memory_order_relaxed);
        if (frame % 60 == 0) {
            const bool loader = GetModuleHandleW(L"vulkan-1.dll") != nullptr;
            log("native-exclusive graphics state %llu %u %u %u", native_scene::exclusive::Word(frame),
                unsigned(loader), unsigned(g_instance != VK_NULL_HANDLE), unsigned(g_device != VK_NULL_HANDLE));
        }
        native_scene::exclusive::report_frame();
        return;
    }''', after=True)
    text = insert(text, 'void gpu_submit(const std::vector<std::shared_ptr<CmdList>>& lists,', '''
    if (native_scene::exclusive::from_launch()) {
        native_scene::exclusive::unexpected_list_access();
        return;
    }
    if (native_scene::exclusive::active()) {
        ++native_scene::exclusive::skipped_submits;
        native_scene::exclusive::discarded_lists += lists.size();
        return;
    }''', after=True)
    return insert(text, 'void present_headless(uint64_t texture) {', '''
    if (native_scene::exclusive::active()) {
        native_scene::exclusive::report_frame();
        return;
    }''', after=True)


def patch_platform(text):
    flags = 'SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_VULKAN |'
    if text.count(flags) != 1:
        raise ValueError('expected one SDL Vulkan window flag')
    text = text.replace(flags, 'SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY |\n'
                        '                                  (native_scene::exclusive::from_launch() ? 0 : SDL_WINDOW_VULKAN) |')
    text = insert(text, 'void* vulkan_get_instance_proc_addr() {', '''
    if (native_scene::exclusive::from_launch()) {
        nx::log("native-exclusive unexpected Vulkan loader request");
        return nullptr;
    }''', after=True)
    source_quiet = '    if (headless() || std::getenv("NX_MUTE")) return false;'
    poll = '        while (SDL_PollEvent(&e)) {'
    if text.count(source_quiet) != 1 or text.count(poll) != 1:
        raise ValueError('expected the desktop audio and SDL event loop entry points')
    text = text.replace(source_quiet, '''    if ((headless() && !native_scene::exclusive::managed_session()) || std::getenv("NX_MUTE")) return false;''')
    text = insert(text, 'void sdl_main_loop() {', '''
    const auto managed_quit = [](SDL_Event& event) {
        if (!native_scene::exclusive::managed_exit_requested()) return false;
        nx::log("native scene managed session stopping");
        event = {};
        event.type = SDL_EVENT_QUIT;
        return true;
    };''', after=True)
    text = text.replace(poll, '        while (managed_quit(e) || SDL_PollEvent(&e)) {')
    return f'#include "{MANAGED_SESSION}"\n' + text


def patch_hid(text):
    text = insert(text, 'namespace nx::nvn {', f'#include "{VIEWER_PAD}"')
    return insert(text, '    read_pad(p);', '    native_scene::exclusive::sample_viewer_pad(p, trace);', after=True)


def patch_scene_pass(text):
    return in_function(text, '039052E0', lambda body: insert(body, 'FramePublication native_frame(c,NXB);', '''
    const native_scene::exclusive::GuestScenePassTrial trial(
        native_frame.frame_id, native_frame.published && c.x[30] == NXB + 0x386d430ull && c.x[2] == 0);
    if (trial.skipped()) return;''', after=True))


# The first two leaves are tail calls from the scene dispatcher. The final
# leaf returns to the dispatcher, which still runs its follow-up callback.
AUXILIARY_SCENE_PASSES = ((5, '03906360', 0x386D430), (7, '03906A20', 0x386D430),
                          (9, '039073C0', 0x38A69B8))


def patch_auxiliary_scene_passes(text):
    for stage, name, caller in AUXILIARY_SCENE_PASSES:
        entry = f'void main_{name}(nx::CPU& NX_RESTRICT c) {{'
        text = insert(text, entry, f'''
    const native_scene::exclusive::GuestScenePassTrial auxiliary(
        native_capture::frame(), c.x[30] == NXB + {caller:#x}ull && c.x[2] == 0, {stage});
    if (auxiliary.skipped()) return;''', after=True)
    return text


def patch_depth_traversal(text):
    # Only the w2=0 callback that walks the depth draw list. The paired w2=1
    # callback and the rest of phase two still run.
    def patch_pass(body):
        anchor = 'x30 = NXB + 0x3905174ull;'
        calls = [line for line in body.splitlines() if anchor in line]
        if len(calls) != 1 or 'nx::call(c, t);' not in calls[0]:
            raise ValueError('expected one depth traversal callback')
        call = calls[0]
        return body.replace(call, '''    {
        const auto source = native_capture::frame();
        native_scene::exclusive::guest_depth_traversal(source,
            c.x[30] == NXB + 0x386d430ull && c.x[2] == 0 && x8 == NXB + 0x3af64d0ull &&
            native_capture::live::producer_only_requested() &&
            native_capture::live::live_mode() == native_capture::live::LiveMode::terrain &&
            native_capture::live::frame_window().contains(source), [&] {
''' + '        ' + call + '''
        });
    }''', 1)

    return in_function(text, '03905108', patch_pass)


def patch_scene_passes(text):
    return patch_depth_traversal(patch_auxiliary_scene_passes(patch_scene_pass(text)))


def generate(parent, out, scene=None, *, game=PRIVATE / 'game', generated=PRIVATE / 'handoff-camera/gen/main'):
    if not parent.is_relative_to(PRIVATE) or not out.is_relative_to(PRIVATE) or out == PRIVATE or out.exists():
        raise ValueError('use the private direct-channel composition and choose a new output')
    sources = load_mapping(parent)
    analysis = game / 'analysis/main.bin'
    verify_inputs(game / 'exefs/main', analysis)
    check_words(analysis, ((0x27D6E8, 0x39017268),))
    sources.setdefault('code_054.cpp', generated / 'code_054.cpp')
    sources.setdefault('platform_sdl.cpp', PLATFORM)
    sources.setdefault('hle_hid.cpp', HID)
    for name in ('nvn_binds.cpp', 'nvn_raster.cpp', 'nvn_copy.cpp'):
        sources.setdefault(name, NVN / name)
    guest_sources = {}
    if scene is not None:
        if not scene.is_relative_to(PRIVATE):
            raise ValueError('use the private composed scene mapping')
        guest_sources = {name: source for name, source in load_mapping(scene).items() if name.startswith('code_')}
        sources.update(guest_sources)
    publishers = {sources[name].parent for name in ('code_1245.cpp', 'code_446.cpp')}
    relinks = {}
    for directory in sorted(publishers):
        publisher = directory / 'present_channel.h'
        if not publisher.is_file():
            raise ValueError('expected the external typed publisher')
        clone = out / directory.name
        clone.mkdir(parents=True, exist_ok=True)
        for path in (*directory.glob('*.h'), *directory.glob('*.inc')):
            text = rebase_includes(path.read_text(encoding='utf-8'), path.parent)
            text = text.replace(directory.as_posix(), clone.as_posix())
            if path == publisher:
                text = patch_publisher(text)
            elif path.name == 'live_capture.h':
                text = patch_terrain_capture(text)
            (clone / path.name).write_text(text, encoding='utf-8')
        for name, path in sources.items():
            if includes_source(path, directory, publisher, set()):
                relinks[name] = directory, clone
    if not {'code_1245.cpp', 'code_446.cpp'} <= relinks.keys():
        raise ValueError('the scene producers did not both reach the takeover publisher')

    patches = {'nvn_cmd.cpp': patch_commands, 'nvn_queue.cpp': patch_queue, 'nvn_state.cpp': patch_state,
               'nvn_vk.cpp': patch_gpu, 'nvn_binds.cpp': patch_binds,
               'nvn_raster.cpp': lambda text: patch_routes(text, 'nvn_raster.cpp'),
               'nvn_copy.cpp': lambda text: patch_routes(text, 'nvn_copy.cpp'),
               'platform_sdl.cpp': patch_platform, 'hle_hid.cpp': patch_hid, 'code_1245.cpp': patch_scene_passes,
               'code_446.cpp': patch_terrain_enqueue, 'code_054.cpp': patch_title}
    changed = relinks.keys() | patches.keys() | guest_sources.keys()
    for name in sorted(changed):
        source = sources[name]
        text = rebase_includes(source.read_text(encoding='utf-8'), source.parent)
        if name in relinks:
            old, new = relinks[name]
            text = text.replace(old.as_posix(), new.as_posix())
        if name in patches:
            text = f'#include "{HEADER}"\n' + patches[name](text)
        target = out / name
        target.write_text(text, encoding='utf-8')
        sources[name] = target
    (out / 'mapping.json').write_text(json.dumps({name: str(path) for name, path in sources.items()}, indent=2) + '\n',
                                      encoding='utf-8')
    (out / 'rebuild.json').write_text(json.dumps(sorted(changed), indent=2) + '\n', encoding='utf-8')


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--parent', type=Path, default=PARENT)
    parser.add_argument('--scene', type=Path, help='Replace the guest scene adapters with a composed private scene')
    parser.add_argument('--game', type=Path, default=PRIVATE / 'game')
    parser.add_argument('--generated-main', type=Path, default=PRIVATE / 'handoff-camera/gen/main')
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    try:
        generate(args.parent.resolve(), args.output.resolve(), args.scene.resolve() if args.scene else None,
                 game=args.game.resolve(), generated=args.generated_main.resolve())
    except (KeyError, OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
