"""Generate the bounded bloom-mask observer or opt-in native splice."""
from argparse import ArgumentParser
from hashlib import sha256
import json
from pathlib import Path
import shutil
from struct import iter_unpack
import subprocess

from ..reference_capture.overlay import insert, verify_inputs
from .overlay import HERE, PRIVATE, RUNTIME_PINS


DEBUG_PIN = 'a3fdd23530b10e6948ab2d4cc44a97f071b98e34d7604954b74fa8ed4b00e638'
GLSLANG = PRIVATE / 'third_party/glslang-16.6.0/bin/glslang.exe'


def replace(text, old, new):
    if text.count(old) != 1:
        raise ValueError(f'Expected one bloom-mask source anchor {old!r}')
    return text.replace(old, new, 1)


def state(text):
    text = insert(text, '#include "nvn.h"', '#include "terminal_witness.h"', after=True)
    return insert(text, 'cmd.i[1] = base_vertex, cmd.i[2] = base_instance, cmd.i[3] = instances;', '''
    const auto frame = terminal_witness::frame();
    if (cmd.n == 4 && cmd.i[0] == 3 && !base_vertex && !base_instance && instances == 1 &&
        terminal_witness::in_window(frame + 1) && terminal_witness::site(c.x[30]) == 0x392fa30) {
        cmd.a[6] = 0x392fa30;
        cmd.a[7] = c.x[0];
        cmd.a[8] = frame;
    }''', after=True)


def draws(text, splice):
    text = insert(text, '#include "nvn_draw_state.h"', '#include "terminal_witness.h"', after=True)
    includes = '#include "bloom_mask_witness.inc"\n'
    begin = '    bloom_note_begin(t, colors, formats, extent, *g_render_pass);'
    if splice:
        includes += '#include "bloom_mask_splice.inc"\n'
        begin += '\n    bloom_arm_pass(cb, t, colors, *g_render_pass);'
    text = insert(text, 'void begin_rendering(VkCommandBuffer cb, const Targets& t) {', includes)
    text = insert(text, '(*g_render_pass) = render_pass_objects();', begin, after=True)
    text = insert(text, 'trace_skin(indexed, c, vs, fs);',
                  '    if (indexed && emit) bloom_mask_witness(t, c, vs, fs, vp, sc, ui_x);')
    if splice:
        text = insert(text, 'trace_skin(indexed, c, vs, fs);', '    BloomDraw bloom;\n    bool native_bloom = false;')
        text = replace(text,
                       '        if (emit) p_vkCmdDrawIndexed(cb, count, uint32_t(std::max(1, c.i[3])), 0, c.i[1], uint32_t(c.i[2]));',
                       '''        if (emit) {
            bloom = bloom_qualified(t, c, vs, fs, vp, sc, ui_x);
            native_bloom = bloom_draw_native(cb, bloom, vp, sc);
            if (!native_bloom) p_vkCmdDrawIndexed(cb, count, uint32_t(std::max(1, c.i[3])), 0, c.i[1], uint32_t(c.i[2]));
        }''')
        text = insert(text, '(*g_pass_written) |= ((1u << t.color_count) - 1) | ((*g_state).depth.depth_write',
                      '    if (emit) bloom_note_producer(cb, t, fs);\n    bloom_after_draw(cb, bloom, native_bloom);', after=True)
    return text


def raw_readback(text):
    text = replace(text, '        if (snap.raw_format == VK_FORMAT_R16G16B16A16_SFLOAT &&',
                   '        const bool bloom = (snap.draw & 0xffff000000000000ull) == 0xb100000000000000ull;\n'
                   '        if (!bloom && snap.raw_format == VK_FORMAT_R16G16B16A16_SFLOAT &&')
    return replace(text, '                std::fwrite(p, 4, size_t(snap.w) * snap.h, f);',
                   '                std::fwrite(p, snap.raw_format == VK_FORMAT_R16G16B16A16_SFLOAT ? 8 : 4,\n'
                   '                            size_t(snap.w) * snap.h, f);')


def shader_header(output, glslang):
    arrays = []
    for stage in ('vert', 'frag'):
        path = output / f'bloom_mask.{stage}.spv'
        subprocess.run([str(glslang), '-V', '--target-env', 'vulkan1.2', '-o', str(path),
                        str(HERE / f'bloom_mask.{stage}')], check=True)
        words = [f'0x{word:08x}u' for word, in iter_unpack('<I', path.read_bytes())]
        rows = [', '.join(words[i:i + 8]) for i in range(0, len(words), 8)]
        arrays.append(f'constexpr uint32_t bloom_mask_{stage}_spv[] = {{\n    ' + ',\n    '.join(rows) + '\n};')
    (output / 'bloom_mask_spirv.h').write_text('\n\n'.join(arrays) + '\n', encoding='ascii')


def generate(game, runtime, output, splice=False, glslang=GLSLANG):
    if not output.is_relative_to(PRIVATE) or output == PRIVATE:
        raise ValueError('Choose a separate output directory under private/')
    analysis = game / 'analysis/main.bin'
    verify_inputs(game / 'exefs/main', analysis)
    with analysis.open('rb') as stream:
        stream.seek(0x392fa2c)
        if stream.read(4) != b'\xbd\x06\x00\x94':
            raise ValueError('The pinned bloom mask draw call at 0x392fa2c changed')
    sources = {}
    variants = [('nvn_state.cpp', RUNTIME_PINS['nvn_state.cpp'], state),
                ('nvn_draw.cpp', RUNTIME_PINS['nvn_draw.cpp'], lambda text: draws(text, splice))]
    if splice:
        variants.append(('nvn_debug.cpp', DEBUG_PIN, raw_readback))
    for name, pin, patch in variants:
        source = (runtime / 'nvn' / name).read_bytes()
        if sha256(source).hexdigest() != pin:
            raise ValueError(f'Pinned run-time source differs for {name}')
        sources[name] = patch(source.decode('utf-8').replace('\r\n', '\n'))
    output.mkdir(parents=True, exist_ok=True)
    headers = ['terminal_witness.h', 'bloom_mask_witness.inc']
    if splice:
        headers.append('bloom_mask_splice.inc')
        shader_header(output, glslang)
    for name in headers:
        shutil.copyfile(HERE / name, output / name)
    for name, source in sources.items():
        (output / name).write_text(source, encoding='utf-8')
    mapping = {name: str(output / name) for name in sources}
    (output / 'mapping.json').write_text(json.dumps(mapping, indent=2) + '\n', encoding='utf-8')


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--game', default=PRIVATE / 'game', type=Path)
    parser.add_argument('--runtime', default=PRIVATE / 'handoff-camera/staged/runtime/src', type=Path)
    parser.add_argument('--output', required=True, type=Path)
    parser.add_argument('--splice', action='store_true')
    parser.add_argument('--glslang', default=GLSLANG, type=Path)
    args = parser.parse_args()
    try:
        generate(args.game.resolve(), args.runtime.resolve(), args.output.resolve(), args.splice, args.glslang.resolve())
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
