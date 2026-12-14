"""Generate a private, observation-only terminal window draw overlay."""
from argparse import ArgumentParser
from hashlib import sha256
import json
from pathlib import Path
import re
import shutil

from ..reference_capture.overlay import ROOT, insert, verify_inputs


HERE = Path(__file__).resolve().parent
PRIVATE = ROOT / 'private'
RUNTIME_PINS = {
    'nvn_state.cpp': '7157508c8f22e89e5dcfb1bed49bfbf4d0a0516e5e5076ce6a622e23c8daea46',
    'nvn_queue.cpp': 'db659e5ac75388df447a4199796ba17740aa58990761114cd1a1572a05c9b7dc',
    'nvn_draw.cpp': 'e5a8c724d82fd589e863e1e5168cf029ce6e7542409fbddce3fd3bb36ffffa1f',
    'nvn_vk.cpp': 'b4f2ce86e9e02cdc5f980e0d4bd0caad07f55994fdc29dc0b232c481dbdf4cbc',
}
GUEST_PINS = {
    0x37b8e38: 0xd63f0100,
    0x37b8f40: 0xd63f0100,
    0x37b8f60: 0xd63f0100,
    0x37b92c8: 0xd63f0100,
    0x384a3fc: 0xd63f0100,  # Qualified direct indexed draw.
    0x384a400: 0xa9564ff4,
    0x3b0ef48: 0xd63f0100,  # Window-present dispatch.
}


def patch_state(text):
    text = insert(text, 'void ReportCounter(CPU& c) {', '    terminal_witness::counter(c);', after=True)
    return insert(text, 'cmd.i[1] = base_vertex, cmd.i[2] = base_instance, cmd.i[3] = instances;',
                  '    terminal_witness::draw_record(c, cmd);', after=True)


def patch_queue(text):
    text = insert(text, 'if (c.x[2]) st<int32_t>(c.x[2], index);', '''
    if (w && index >= 0 && size_t(index) < w->textures.size())
        terminal_witness::window("acquire", c.x[30], c.x[0], index, w->textures[size_t(index)]);''')
    return insert(text, 'uint64_t texture = w->textures[size_t(c.x[2])];', '''
            terminal_witness::window("queue", c.x[30], c.x[1], int(c.x[2]), texture);''', after=True)


def patch_draw(text):
    return insert(text, 'trace_skin(indexed, c, vs, fs);', '''
    if (indexed && emit && terminal_witness::in_window(terminal_witness::frame()) &&
        c.n == 4 && c.i[0] == 6 && t.color_count == 1 && !t.depth &&
        vs && vs->hash == "b157817611dd7497" && fs && fs->hash == "926c63b0b9b0a7b6") {
        const auto* object = get<Texture>(t.colors[0]);
        if (object && object->window && object->width == 1600 && object->height == 900) {
            using terminal_witness::Word;
            uint64_t src = 0;
            SamplerInfo sampler;
            texture_for((*g_state).textures[1][0], src, sampler);
            const auto* target = (*g_pass_images)[0];
            const auto* source = get<Texture>(src);
            log("terminal-witness replay %llu %llu %llx %llx %llx %llx %llx %llx %llx %x %u %u",
                Word(terminal_witness::frame()), Word(c.a[8]), Word(c.a[6]), Word(c.a[7]), Word(c.a[0]),
                Word(t.colors[0]), Word(target ? uintptr_t(target->image) : 0),
                Word(source ? source->gpu : 0), Word(source && source->image ? uintptr_t(source->image->image) : 0),
                (*g_state).mask.mask[0], t.views.level[0], t.views.layer[0]);
            terminal_witness::readiness("replay", terminal_witness::frame());
            const auto& state = *g_state;
            log("terminal-raster %llu vp %g %g %g %g sc %d %d %u %u fixed %u %u %u %u %u",
                Word(terminal_witness::frame()), vp.x, vp.y, vp.width, vp.height,
                sc.offset.x, sc.offset.y, sc.extent.width, sc.extent.height, state.color.blend_enable[0],
                state.color.alpha_test, state.color.logic_op, state.polygon.cull, state.depth.depth_write);
            if (source)
                log("terminal-raster %llu sampler %x %u %u %u %u %u %u %u",
                    Word(terminal_witness::frame()), source->format, source->width, source->height,
                    sampler.min_filter, sampler.mag_filter, sampler.wrap[0], sampler.wrap[1], sampler.compare_mode);
        }
    }''')


def patch_vk(text):
    return insert(text, 'int32_t src_crop[4];', '''
    if (terminal_witness::in_window(terminal_witness::frame())) {
        using terminal_witness::Word;
        const auto* object = get<Texture>(texture);
        log("terminal-witness present-input %llu %llx %llx %llx %u",
            Word(terminal_witness::frame()), Word(texture), Word(object ? object->gpu : 0),
            Word(src ? uintptr_t(src->image) : 0), src ? uint32_t(src->layout) : 0);
        terminal_witness::readiness("present-input", terminal_witness::frame());
        if (crop)
            log("terminal-raster %llu crop %d %d %d %d", Word(terminal_witness::frame()),
                crop[0], crop[1], crop[2], crop[3]);
    }''')


def patch_headless_vk(text):
    return insert(text, 'bool due = frame_dump_due(presents);', '''
    if (terminal_witness::in_window(terminal_witness::frame())) {
        using terminal_witness::Word;
        const auto frame = terminal_witness::frame();
        const auto* object = get<Texture>(texture);
        const Word image = Word(src ? uintptr_t(src->image) : 0);
        log("terminal-witness present-input %llu %llx %llx %llx %u", Word(frame), Word(texture),
            Word(object ? object->gpu : 0), image, src ? uint32_t(src->layout) : 0);
        log("terminal-headless present %llu %llu %llx %llx %u %u %u %u",
            Word(frame), Word(presents), Word(texture), image, unsigned(plat::live_files()), unsigned(due),
            unsigned(every), unsigned(framegen_wanted()));
    }''', after=True)


def rebase_includes(text, directory):
    def replace(match):
        include = (directory / match[1]).resolve()
        return f'#include "{include.as_posix()}"' if include.is_file() else match[0]
    return re.sub(r'^#include "([^"]+)"', replace, text, flags=re.MULTILINE)


def generate(game, runtime, output, presentation=None, *, headless=False):
    if not output.is_relative_to(PRIVATE) or output == PRIVATE:
        raise ValueError('Choose an overlay directory under private/')
    if headless and presentation is None:
        raise ValueError('The headless terminal witness requires the external channel composition')
    analysis = game / 'analysis/main.bin'
    verify_inputs(game / 'exefs/main', analysis)
    with analysis.open('rb') as source:
        for address, word in GUEST_PINS.items():
            source.seek(address)
            if int.from_bytes(source.read(4), 'little') != word:
                raise ValueError(f'Unexpected guest instruction at {address:#x}')
    mapping = {}
    if presentation is not None:
        if not presentation.is_relative_to(PRIVATE) or presentation == output:
            raise ValueError('Use a separate private presentation overlay')
        mapping = json.loads((presentation / 'mapping.json').read_text(encoding='utf-8'))
        if any(not Path(path).resolve().is_relative_to(PRIVATE) or not Path(path).is_file()
               for path in mapping.values()):
            raise ValueError('The parent mapping must identify existing private inputs')
        if not (presentation / 'present_feed.h').is_file() or 'nvn_vk.cpp' not in mapping:
            raise ValueError('Expected a presentation overlay with an exact prepared frame and source')
        if set(mapping) & (set(RUNTIME_PINS) - {'nvn_vk.cpp'}):
            raise ValueError('The parent must use the other three original stock units')

    sources = {}
    for name, transform, include in (('nvn_state.cpp', patch_state, 'nvn.h'),
                                     ('nvn_queue.cpp', patch_queue, 'nvn.h'),
                                     ('nvn_draw.cpp', patch_draw, 'nvn_draw_state.h'),
                                     ('nvn_vk.cpp', patch_headless_vk if headless else patch_vk, 'nvn_vk.h')):
        path = runtime / 'nvn' / name
        raw = path.read_bytes()
        if sha256(raw).hexdigest() != RUNTIME_PINS[name]:
            raise ValueError(f'Pinned runtime differs at {path}')
        if presentation is not None and name == 'nvn_vk.cpp':
            path = Path(mapping[name])
            text = path.read_text(encoding='utf-8')
            if text.count('native_presentation::prepared_frame.store(frame, std::memory_order_release);') != 1:
                raise ValueError('Expected the exact early presentation readiness publisher')
            if headless and not (presentation / 'present_channel.h').is_file():
                raise ValueError('Expected the independent external scene channel publisher')
            text = rebase_includes(text, path.parent)
        else:
            text = raw.decode('utf-8').replace('\r\n', '\n')
        header = '#include "terminal_witness.h"'
        if presentation is not None and not headless:
            header = '#define NX_TERMINAL_NATIVE_READY\n' + header
        sources[name] = insert(transform(text), f'#include "{include}"', header, after=True)
    output.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(HERE / 'terminal_witness.h', output / 'terminal_witness.h')
    if presentation is not None and not headless:
        header = (output / 'terminal_witness.h').read_text(encoding='utf-8')
        (output / 'terminal_witness.h').write_text(rebase_includes(header, presentation), encoding='utf-8')
    for name, text in sources.items():
        (output / name).write_text(text, encoding='utf-8')
    mapping.update({name: str(output / name) for name in sources})
    (output / 'mapping.json').write_text(json.dumps(mapping, indent=2) + '\n', encoding='utf-8')


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--game', default=PRIVATE / 'game', type=Path)
    parser.add_argument('--runtime', default=PRIVATE / 'handoff-camera/staged/runtime/src', type=Path)
    parser.add_argument('--presentation-overlay', type=Path)
    parser.add_argument('--headless-audit', action='store_true')
    parser.add_argument('--output', required=True, type=Path)
    args = parser.parse_args()
    try:
        generate(args.game.resolve(), args.runtime.resolve(), args.output.resolve(),
                 args.presentation_overlay.resolve() if args.presentation_overlay else None,
                 headless=args.headless_audit)
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
