"""Compose the two pinned water-wave recording markers over a private material overlay."""
from argparse import ArgumentParser
from hashlib import sha256
import json
from pathlib import Path
import shutil

from ..reference_capture.overlay import insert, verify_inputs
from .material_overlay import HERE, PRIVATE


SOURCE = 'code_454.cpp'
PINS = (0x14CA194, 0x14CA5A8)
GUEST_SHA = '9af187bd8b9e28a23cf5d71a1d8be9772dcbeb4382d74a6526c90832f51155cb'
REPLAY_SHA = '88b3f75d62088ea586237052f8f429e922f6bb9860015d7af00aa9733cd196b7'


def replace(text, old, new):
    if text.count(old) != 1:
        raise ValueError(f'Expected one wave marker anchor {old!r}')
    return text.replace(old, new, 1)


def patch_guest(text):
    function = 'void main_014C8D90(nx::CPU& NX_RESTRICT c) {'
    if text.count(function) != 1:
        raise ValueError('Expected one generated recording function main_014C8D90')
    head, body = text.split(function, 1)
    body, tail = body.split('\n}', 1)
    for site in PINS:
        anchor = f'x30 = NXB + 0x{site + 4:x}ull;'
        lines = [line for line in body.splitlines() if anchor in line]
        if len(lines) != 1 or not lines[0].endswith('// blr x8'):
            raise ValueError(f'Expected the original wave wrapper return at {site + 4:#x}')
        original = lines[0]
        body = replace(body, original, replace(original, 'nx::call(c, t);',
                                              'if (!nx::nvn::record_native_wave(c, t)) nx::call(c, t);'))
    return (head + '\nnamespace nx::nvn { bool record_native_wave(const nx::CPU&, uint64_t); }\n\n' +
            function + body + '\n}' + tail)


def patch_state(text):
    text = insert(text, '#include "nvn.h"', '#include "nvn_vk.h"\n#include "wave_command_marker.h"', after=True)
    return insert(text, 'uint64_t recorded_draws() { return g_recorded_draws; }', '''bool record_native_wave(const CPU& cpu, uint64_t target) {
    using namespace wave_command_marker;
    const auto frame = g_frame.load(std::memory_order_relaxed);
    if (!center() || frame != center() || parallel_replay_on() || parallel_plan_on() ||
        !cpu.x[0] || uint32_t(cpu.x[1]) != 5 || uint32_t(cpu.x[2]) > 2 || uint32_t(cpu.x[3]) != 4 || !cpu.x[4])
        return false;
    const auto* module = module_at(cpu.x[30]);
    if (!module || module->base != kModuleBase) return false;
    const auto site = cpu.x[30] - module->base;
    if (!known_site(site)) return false;
    static const auto draw_elements = hle_address("nvnCommandBufferDrawElements");
    if (target != draw_elements) return false;

    struct RecordedPair { uint64_t frame = 0, buffer = 0; bool normal = false; };
    static thread_local RecordedPair pair;
    if (site == height_site) {
        if (pair.frame == frame) return false;
        pair = {frame, cpu.x[0], false};
    } else {
        if (pair.frame != frame || pair.buffer != cpu.x[0] || pair.normal) return false;
        pair.normal = true;
    }
    const auto epoch = current_epoch();
    record(cpu.x[0], encode(cpu, site, frame, epoch));
    g_recorded_draws.fetch_add(1, std::memory_order_relaxed);
    log("river-wave marker record %llu %llx %llx %llu", static_cast<unsigned long long>(frame),
        static_cast<unsigned long long>(site), static_cast<unsigned long long>(cpu.x[0]),
        static_cast<unsigned long long>(epoch));
    return true;
}
''')


def patch_replay(text):
    text = insert(text, '#include "nvn_vk.h"', '#include "wave_command_marker.h"', after=True)
    return insert(text, 'void replay_cmd(VkCommandBuffer& cb, Targets& st, const Cmd& c, const CmdList& list) {', '''
    if (c.op == wave_command_marker::op) {
        const auto frame = g_frame.load(std::memory_order_relaxed);
        if (!parallel_replay_on() && !replay_slot() &&
            wave_command_marker::qualified(c, list, frame, replay_tls().mark) && wave_command_marker::first_issue(c, frame)) {
            draw_call(cb, st, c.n, true, c);
        } else {
            const Cmd stock = wave_command_marker::stock_draw(c);
            draw_command(cb, stock, list, st);
        }
        return;
    }''', after=True)


def patch_draw(text):
    text = insert(text, '#include "nvn_draw_state.h"', '#include "wave_command_marker.h"', after=True)
    return replace(text, '        if (emit && !wave_native(cb, t, c, vs, fs, vp, sc)) p_vkCmdDrawIndexed(cb, count, uint32_t(std::max(1, c.i[3])), 0, c.i[1], uint32_t(c.i[2]));', '''        if (emit && wave_command_marker::tagged(c)) {
            const bool selected = c.op == wave_command_marker::op && vs && vs->hash == "0868ddfdd7d84d1f" && fs &&
                fs->hash == (c.a[6] == wave_command_marker::height_site ? "8ca03f9518cdc39c" : "08d77ec4d58136e4");
            const bool native = selected && wave_native(cb, t, c, vs, fs, vp, sc);
            if (!native) {
                const Cmd stock = wave_command_marker::stock_draw(c);
                p_vkCmdDrawIndexed(cb, uint32_t(stock.i[0]), uint32_t(std::max(1, stock.i[3])), 0,
                                   stock.i[1], uint32_t(stock.i[2]));
            }
            wave_command_marker::issue(c, native);
        } else if (emit && !wave_native(cb, t, c, vs, fs, vp, sc)) {
            p_vkCmdDrawIndexed(cb, count, uint32_t(std::max(1, c.i[3])), 0, c.i[1], uint32_t(c.i[2]));
        }''')


def read(path, pin=None):
    data = path.read_bytes()
    if pin and sha256(data).hexdigest() != pin:
        raise ValueError(f'The pinned wave source differs at {path}')
    return data.decode('utf-8').replace('\r\n', '\n')


def generate(game, runtime, generated, parent, output):
    if not output.is_relative_to(PRIVATE) or output.exists():
        raise ValueError('Choose a new private wave recording overlay directory')
    analysis = game / 'analysis/main.bin'
    verify_inputs(game / 'exefs/main', analysis)
    with analysis.open('rb') as stream:
        for address in PINS:
            stream.seek(address)
            if stream.read(4) != bytes.fromhex('00013fd6'):
                raise ValueError(f'Unexpected wave draw instruction at {address:#x}')

    mapping = json.loads(parent.read_text(encoding='utf-8'))
    state = Path(mapping['nvn_state.cpp'])
    draw = Path(mapping['nvn_draw.cpp'])
    replay = Path(mapping['nvn_replay.cpp']) if 'nvn_replay.cpp' in mapping else runtime / 'nvn/nvn_replay.cpp'
    guest = Path(mapping[SOURCE]) if SOURCE in mapping else generated / SOURCE
    units = {SOURCE: patch_guest(read(guest, None if SOURCE in mapping else GUEST_SHA)),
             'nvn_state.cpp': patch_state(read(state)), 'nvn_draw.cpp': patch_draw(read(draw)),
             'nvn_replay.cpp': patch_replay(read(replay, None if 'nvn_replay.cpp' in mapping else REPLAY_SHA))}
    output.mkdir(parents=True)
    header_dirs = [parent.parent, state.parent, draw.parent]
    if 'nvn_replay.cpp' in mapping:
        header_dirs.append(replay.parent)
    if SOURCE in mapping:
        header_dirs.append(guest.parent)
    for source in dict.fromkeys(header_dirs):
        for header in (*source.glob('*.h'), *source.glob('*.inc')):
            destination = output / header.name
            if destination.exists() and destination.read_bytes() != header.read_bytes():
                raise ValueError(f'Conflicting composed header {header.name}')
            if not destination.exists():
                shutil.copyfile(header, destination)
    shutil.copyfile(HERE / 'wave_command_marker.h', output / 'wave_command_marker.h')
    for name, text in units.items():
        path = output / name
        path.write_text(text, encoding='utf-8')
        mapping[name] = str(path)
    (output / 'mapping.json').write_text(json.dumps(mapping, indent=2) + '\n', encoding='utf-8')


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--game', type=Path, default=PRIVATE / 'game')
    parser.add_argument('--runtime', type=Path, default=PRIVATE / 'handoff-camera/staged/runtime/src')
    parser.add_argument('--generated', type=Path, default=PRIVATE / 'handoff-camera/gen/main')
    parser.add_argument('--parent', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    try:
        generate(args.game.resolve(), args.runtime.resolve(), args.generated.resolve(), args.parent.resolve(),
                 args.output.resolve())
    except (OSError, KeyError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
