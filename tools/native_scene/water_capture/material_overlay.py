"""Build a private, read-only witness for the ordinary river material draw."""
from argparse import ArgumentParser
from hashlib import sha256
import json
from pathlib import Path
import shutil
import subprocess

from ..reference_capture.overlay import ROOT, insert, verify_inputs
from . import overlay as water


PRIVATE = ROOT / 'private'
HERE = Path(__file__).resolve().parent
DRAW_SHA256 = 'e5a8c724d82fd589e863e1e5168cf029ce6e7542409fbddce3fd3bb36ffffa1f'
DEBUG_SHA256 = 'a3fdd23530b10e6948ab2d4cc44a97f071b98e34d7604954b74fa8ed4b00e638'
STATE_SHA256 = '7157508c8f22e89e5dcfb1bed49bfbf4d0a0516e5e5076ce6a622e23c8daea46'
PINNED_SITES = {0x14b60e0: 0xaa0003e4, 0x14b60f8: 0xd63f0100}


def generate(game, runtime, parent, output, *, wave_witness=False, native_wave=False, wave_origin=False):
    if not output.is_relative_to(PRIVATE) or output == parent or output.exists():
        raise ValueError('Choose a new private water material overlay directory')
    main, analysis = game / 'exefs/main', game / 'analysis/main.bin'
    verify_inputs(main, analysis)
    with analysis.open('rb') as stream:
        for address, expected in PINNED_SITES.items():
            stream.seek(address)
            if int.from_bytes(stream.read(4), 'little') != expected:
                raise ValueError(f'Unexpected river material instruction at {address:#x}')
    mapping = json.loads((parent / 'mapping.json').read_text(encoding='utf-8'))
    source = Path(mapping[water.SOURCE]).read_text(encoding='utf-8')
    if 'native_water_capture.h' not in source or 'nvn_draw.cpp' in mapping:
        raise ValueError('Start with the ordinary river reference overlay')
    statement = ('''    if (const auto id = native_capture::frame(); native_capture::sink().range(id)) {
        const auto selector = nx::ld<uint32_t>(x26 + x28 * 0x28 + 28);
        native_capture::sink().add({22, selector, id, x19, x28, x4, x1, x2, x3});
        if (uint32_t(x1) == 5 && uint32_t(x2) == 2 && uint32_t(x3) == 4 && !selector)
            nx::nvn::native_river_material_note(id,x4);
    }''')
    source = insert(source, 'x30 = NXB + 0x14b60fcull;', statement)
    source = ('#include "native_water_capture.h"\n'
              'namespace nx::nvn { void native_river_material_note(uint64_t, uint64_t); }\n' + source)
    draw = (runtime / 'nvn/nvn_draw.cpp').read_bytes()
    if sha256(draw).hexdigest() != DRAW_SHA256:
        raise ValueError('The stock draw unit differs from the river material witness pin')
    host = draw.decode('utf-8').replace('\r\n', '\n')
    host = insert(host, 'void draw_issue(VkCommandBuffer cb,', '#include "material_stock.inc"\n')
    host = insert(host, '    trace_skin(indexed, c, vs, fs);', '    if (indexed && emit) river_material_witness(t, c, vs, fs);')
    host = insert(host, 'void draw_end_submit() {',
                  'void native_river_material_note(uint64_t id, uint64_t index) { river_material_note(id, index); }\n')
    host = '#include <set>\n#include <tuple>\n' + host
    sources = [(water.SOURCE, source)]
    if wave_origin:
        state = (runtime / 'nvn/nvn_state.cpp').read_bytes()
        if sha256(state).hexdigest() != STATE_SHA256 or 'nvn_state.cpp' in mapping:
            raise ValueError('The stock record unit differs from the wave origin pin')
        state = state.decode('utf-8').replace('\r\n', '\n')
        state = insert(state, '#include "nvn.h"', '#include "wave_record.h"', after=True)
        state = insert(state, 'cmd.i[1] = base_vertex, cmd.i[2] = base_instance, cmd.i[3] = instances;',
                       '    native_water_record::observe(c, cmd);', after=True)
        sources.append(('nvn_state.cpp', state))
        host = insert(host, '#include "material_stock.inc"', '#include "wave_record.h"', after=True)
        host = insert(host, '    trace_skin(indexed, c, vs, fs);', '''    if (indexed && emit && fs &&
        native_water_record::center() && nx::g_frame.load(std::memory_order_relaxed) == native_water_record::center() + 1 &&
        (fs->hash == "8ca03f9518cdc39c" || fs->hash == "08d77ec4d58136e4" || fs->hash == "87b23ea9bfa106a5"))
        log("river-wave origin %s %s %llx %llu %llx %u", vs->hash.c_str(), fs->hash.c_str(),
            static_cast<unsigned long long>(c.a[6]), static_cast<unsigned long long>(c.a[8]),
            static_cast<unsigned long long>(c.a[7]), unsigned(c.n));''')
    if wave_witness or native_wave:
        debug = (runtime / 'nvn/nvn_debug.cpp').read_bytes()
        if sha256(debug).hexdigest() != DEBUG_SHA256 or 'nvn_debug.cpp' in mapping:
            raise ValueError('The stock readback unit differs from the wave witness pin')
        debug = debug.decode('utf-8').replace('\r\n', '\n')
        debug = debug.replace('img.format == VK_FORMAT_R32_SFLOAT || img.format == VK_FORMAT_R16G16_SFLOAT',
                              'img.format == VK_FORMAT_R16_SFLOAT || img.format == VK_FORMAT_R32_SFLOAT || '
                              'img.format == VK_FORMAT_R16G16_SFLOAT', 1)
        debug = debug.replace('std::fwrite(p, 4, size_t(snap.w) * snap.h, f);',
                              'std::fwrite(p, snap.raw_format == VK_FORMAT_R16_SFLOAT ? 2 : 4, '
                              'size_t(snap.w) * snap.h, f);', 1)
        sources.append(('nvn_debug.cpp', debug))
        host = insert(host, '#include "material_stock.inc"', '#include "wave_stock.inc"', after=True)
        host = insert(host, '    if ((*t_bail)) return false;  // a parallel replay worker gave up the chunk: nothing more is recorded',
                      '    const auto wave_witness = wave_before(cb, t, vs, fs);', after=True)
        host = insert(host, '    // NX_SNAP_FS=<hash>,<hash>[@<first draw>]: also snapshot after draws with those fragment shaders (8 at most, or',
                      '    wave_after(cb, wave_witness);')
    if native_wave:
        host = insert(host, '#include "wave_stock.inc"', '#include "wave_native.inc"', after=True)
        original = 'if (emit) p_vkCmdDrawIndexed(cb, count,'
        if host.count(original) != 1:
            raise ValueError('The stock indexed issue differs from the wave replacement pin')
        host = host.replace(original, 'if (emit && !wave_native(cb, t, c, vs, fs, vp, sc)) p_vkCmdDrawIndexed(cb, count,')
        host = insert(host, "void draw_end_submit() {  // after the submit's fence: compute results to guest memory, debug snapshots",
                      '    wave_retire();', after=True)
    sources.append(('nvn_draw.cpp', host))
    output.mkdir(parents=True)
    shutil.copyfile(HERE / 'material_stock.inc', output / 'material_stock.inc')
    if wave_origin:
        shutil.copyfile(HERE / 'wave_record.h', output / 'wave_record.h')
    if wave_witness or native_wave:
        shutil.copyfile(HERE / 'wave_stock.inc', output / 'wave_stock.inc')
    if native_wave:
        shutil.copyfile(HERE / 'wave_native.inc', output / 'wave_native.inc')
        glslang = PRIVATE / 'third_party/glslang-16.6.0/bin/glslang.exe'
        for stage in ('vert', 'frag'):
            symbol = f'wave_image_{stage}_spv'
            subprocess.run([str(glslang), '--target-env', 'vulkan1.0', '--vn', symbol,
                            '-o', str(output / f'{symbol}.h'), str(HERE / f'wave_image.{stage}')], check=True)
    for header in ('native_capture.h', 'native_water_capture.h'):
        shutil.copyfile(parent / header, output / header)
    for name, text in sources:
        path = output / name
        path.write_text(text, encoding='utf-8')
        mapping[name] = str(path)
    (output / 'mapping.json').write_text(json.dumps(mapping, indent=2) + '\n', encoding='utf-8')


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--game', type=Path, default=PRIVATE / 'game')
    parser.add_argument('--runtime', type=Path, default=PRIVATE / 'handoff-camera/staged/runtime/src')
    parser.add_argument('--parent', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--wave-witness', action='store_true', help='Add bounded full wave field attachment readbacks')
    parser.add_argument('--native-wave', action='store_true', help='Compile the guarded native image update in the private player')
    parser.add_argument('--wave-origin', action='store_true', help='Tag bounded stock wave draws at their exact recording calls')
    args = parser.parse_args()
    try:
        generate(args.game.resolve(), args.runtime.resolve(), args.parent.resolve(), args.output.resolve(),
                 wave_witness=args.wave_witness, native_wave=args.native_wave, wave_origin=args.wave_origin)
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
