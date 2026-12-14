"""Replace the pinned final-copy recorder call with an ordered fallback marker."""
from argparse import ArgumentParser
from hashlib import sha256
import json
from pathlib import Path

from . import headless_cut_overlay as cut
from . import overlay as terminal
from .wave_ao_overlay import load_mapping
from ..reference_capture.overlay import in_function


SOURCE = 'code_1229.cpp'
SOURCE_SHA = 'f00c25b25881b284fd90660bbb2fdfd3509775765d1d3fd04fbe1b753e9d8ed4'
GUEST_RETURN = 'x30 = NXB + 0x384a400ull;'
PARENT = terminal.PRIVATE / 'native-render-feedback/terminal-cut/wave-ao-terminal-proof'
GENERATED = terminal.PRIVATE / 'handoff-camera/gen/main'


def patch_guest(text):
    def replace_call(body):
        matches = [line for line in body.splitlines() if GUEST_RETURN in line]
        if len(matches) != 1 or not matches[0].endswith('// blr x8') or matches[0].count('nx::call(c, t);') != 1:
            raise ValueError('expected the pinned final-copy guest call')
        replaced = matches[0].replace('nx::call(c, t);', 'if (!nx::nvn::record_native_terminal(c, t)) nx::call(c, t);')
        return ('namespace nx::nvn { bool record_native_terminal(const nx::CPU&, uint64_t); }\n\n' +
                body.replace(matches[0], replaced))

    if text.count('void main_03849E90(nx::CPU& NX_RESTRICT c) {') != 1:
        raise ValueError('expected the pinned final-copy function')
    return in_function(text, '03849E90', replace_call)


def patch_state(text):
    text = terminal.insert(text, '#include "nvn.h"', cut.include('terminal_record_marker.h'), after=True)
    return terminal.insert(text, 'uint64_t recorded_draws() { return g_recorded_draws; }', '''bool record_native_terminal(const CPU& cpu, uint64_t target) {
    using namespace terminal_headless_cut;
    using terminal_witness::Word;
    if (!recording_enabled() || (!active() && !forced()) ||
        !setting("NX_TERMINAL_CLOSED_INPUT", "1") || !setting("NX_HEADLESS", "1") ||
        !setting("NX_LIVE", "0") || !setting("NX_DRAW_MERGE", "0") ||
        parallel_replay_on() || parallel_plan_on())
        return false;

    const auto frame = terminal_witness::frame();
    const auto& opening = terminal_witness::recorder;
    if (!in_scope(frame) || !source_sent(frame - 1) || opening.frame != frame ||
        !cpu.x[0] || opening.command_buffer != cpu.x[0] || !cpu.x[4] ||
        uint32_t(cpu.x[1]) != 4 || uint32_t(cpu.x[2]) > 2 || uint32_t(cpu.x[3]) != 6 ||
        terminal_witness::site(cpu.x[30]) != terminal_record_marker::site)
        return false;
    static const auto draw_elements = hle_address("nvnCommandBufferDrawElements");
    if (!draw_elements || target != draw_elements) return false;

    const auto epoch = current_epoch();
    static thread_local uint64_t recorded = 0;
    if (!epoch || recorded == frame) return false;
    record(cpu.x[0], terminal_record_marker::encode(cpu, frame, epoch));
    recorded = frame;
    g_recorded_draws.fetch_add(1, std::memory_order_relaxed);
    log("terminal-record marker %llu %llx %llx %u %llu", Word(frame), Word(cpu.x[0]),
        Word(cpu.x[4]), uint32_t(cpu.x[2]), Word(epoch));
    return true;
}
''')


def patch_replay(text):
    text = terminal.insert(text, '#include "nvn_vk.h"', cut.include('terminal_record_marker.h'), after=True)
    return terminal.insert(text, 'void replay_cmd(VkCommandBuffer& cb, Targets& st, const Cmd& c, const CmdList& list) {', '''
    if (c.op == terminal_record_marker::op) {
        const auto frame = g_frame.load(std::memory_order_relaxed);
        const bool admit = !parallel_replay_on() && !replay_slot() &&
            terminal_record_marker::qualified(c, list, frame, replay_tls().mark);
        const Cmd draw = terminal_record_marker::stock_draw(c, admit);
        using Word = unsigned long long;
        log("terminal-record replay %llu %llu %llx %llx %u %llu %u", Word(c.a[8]), Word(frame),
            Word(c.a[7]), Word(c.a[0]), c.mask, Word(list.epoch), unsigned(admit));
        draw_command(cb, draw, list, st);
        return;
    }''', after=True)


def generate(parent, generated, out):
    if not parent.is_relative_to(terminal.PRIVATE) or not out.is_relative_to(terminal.PRIVATE) or out.exists():
        raise ValueError('choose a new private output and the verified combined headless overlay')
    mapping = load_mapping(parent)
    if SOURCE in mapping:
        raise ValueError('terminal guest source already has a replacement')
    guest = (generated / SOURCE).read_bytes()
    if sha256(guest).hexdigest() != SOURCE_SHA:
        raise ValueError('pinned terminal guest source differs')
    state, replay, draw = (mapping[name] for name in ('nvn_state.cpp', 'nvn_replay.cpp', 'nvn_draw.cpp'))
    draw_source = terminal.rebase_includes(draw.read_text(encoding='utf-8'), draw.parent)
    if (not state.is_relative_to(parent) or not draw.is_relative_to(parent) or
            cut.include('headless_cut_issue.inc') not in draw_source):
        raise ValueError('expected the combined terminal issue guard')
    units = {SOURCE: patch_guest(guest.decode('utf-8')),
             state.name: patch_state(terminal.rebase_includes(state.read_text(encoding='utf-8'), state.parent)),
             replay.name: patch_replay(terminal.rebase_includes(replay.read_text(encoding='utf-8'), replay.parent)),
             draw.name: draw_source}
    out.mkdir(parents=True)
    for name, text in units.items():
        path = out / name
        path.write_text(text, encoding='utf-8', newline='\n')
        mapping[name] = path
    (out / 'mapping.json').write_text(json.dumps({name: str(path) for name, path in mapping.items()}, indent=2) + '\n',
                                      encoding='utf-8')
    (out / 'rebuild.json').write_text(json.dumps(sorted(units), indent=2) + '\n', encoding='utf-8')


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--parent', type=Path, default=PARENT)
    parser.add_argument('--generated', type=Path, default=GENERATED)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    try:
        generate(args.parent.resolve(), args.generated.resolve(), args.output.resolve())
    except (OSError, KeyError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
