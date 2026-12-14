"""Observe the WaveSimulation vertex sources and trace the actual fragment constants."""
from argparse import ArgumentParser
from hashlib import sha256
import json
from pathlib import Path
import shutil
from struct import unpack

from ..reference_capture.overlay import ROOT, in_function, insert, verify_inputs


HERE = Path(__file__).resolve().parent
PRIVATE = ROOT / 'private'
FILE = 'code_454.cpp'
BINDS_SHA256 = 'f1bafc73727cb71fea44d3d87552e99b90943b5892407c7dd53f207c1e1fdf15'
SITES = {
    0x14CA14C: 'vertices(0,x19,x0,x1,x2,x3)',
    0x14CA194: 'submit(0,x19,x0,x1,x2,x3,x4)',
    0x14CA560: 'vertices(1,x19,x0,x1,x2,x3)',
    0x14CA5A8: 'submit(1,x19,x0,x1,x2,x3,x4)',
}
REQUIRED_HEADERS = ('material_stock.inc', 'wave_stock.inc', 'native_capture.h')
OPTIONAL_HEADERS = ('wave_native.inc', 'wave_image_vert_spv.h', 'wave_image_frag_spv.h', 'wave_record.h')


def generate(game, generated, parent, output):
    if not output.is_relative_to(PRIVATE) or output.exists():
        raise ValueError('Choose a new private directory for the wave sources')
    analysis = game / 'analysis/main.bin'
    verify_inputs(game / 'exefs/main', analysis)
    with analysis.open('rb') as stream:
        for site in SITES:
            stream.seek(site)
            if unpack('<I', stream.read(4))[0] != 0xD63F0100:
                raise ValueError(f'unexpected WaveSimulation passthrough instruction at {site:#x}')

    mapping = json.loads((parent / 'mapping.json').read_text(encoding='utf-8'))
    origin = Path(mapping[FILE]) if FILE in mapping else generated / FILE
    guest = origin.read_text(encoding='utf-8')

    def observe(text):
        for site, call in SITES.items():
            text = insert(text, f'x30 = NXB + {site + 4:#x}ull;',
                          f'    native_wave_source::{call};')
        return text

    guest = '#include "native_wave_source.h"\n' + in_function(guest, '014C8D90', observe)
    draw_file = Path(mapping['nvn_draw.cpp'])
    host = draw_file.read_text(encoding='utf-8')
    host = insert(host, 'void native_river_material_note(', '''bool native_wave_vertex_copy(uint64_t address, uint64_t bytes, uint32_t* output) {
    constexpr uint64_t size = 16 * sizeof(uint32_t);
    const auto* source = bytes >= size ? river_gpu_bytes(address, size) : nullptr;
    if (!output || !source) return false;
    std::memcpy(output, source, size);
    return true;
}

void native_wave_trace_uniform(const CPU& cpu, const Cmd& command) {
    const auto picked = river_material_frame();
    const auto frame = nx::g_frame.load(std::memory_order_relaxed);
    if (!picked || frame != picked || command.op != Cmd::BindUniformBuffer ||
        command.i[0] < 0 || command.i[0] > 5 || command.i[1] < 0 || command.i[1] > 5 || command.a[1] < 32) return;
    const auto* source = river_gpu_bytes(command.a[0], 32);
    if (!source) return;
    std::array<uint32_t, 8> words;
    std::memcpy(words.data(), source, sizeof(words));
    if (words[0] != 0x3b800000 || words[1] != 0x3b800000) return;
    const auto* module = nx::module_at(cpu.x[30]);
    if (!module || module->base != nx::kModuleBase) return;
    using Word = unsigned long long;
    log("river-wave uniform-origin %llu %llx %llx %u %u %llx %x %x %x %x %x %x %x %x",
        Word(frame), Word(cpu.x[30] - module->base), Word(cpu.x[0]), uint32_t(command.i[0]), uint32_t(command.i[1]),
        Word(command.a[0]), words[0], words[1], words[2], words[3], words[4], words[5], words[6], words[7]);
}''')
    state_path = Path(mapping['nvn_state.cpp'])
    binds_path = Path(mapping['nvn_binds.cpp']) if 'nvn_binds.cpp' in mapping else None
    if binds_path is None:
        checkpoint = PRIVATE / 'handoff-camera/staged/runtime/src/nvn/nvn_binds.cpp'
        if sha256(checkpoint.read_bytes()).hexdigest() != BINDS_SHA256:
            raise ValueError('unexpected staged NVN range binding source')
        binds_path = checkpoint

    def declare(text):
        return insert(text, '#include "nvn.h"',
                      'namespace nx::nvn { void native_wave_trace_uniform(const CPU&, const Cmd&); }', after=True)

    state = declare(state_path.read_text(encoding='utf-8'))
    state = insert(state, '    record_uniform(c, cmd);', '    native_wave_trace_uniform(c, cmd);')
    binds = declare(binds_path.read_text(encoding='utf-8'))
    anchor = '    for (int32_t k = 0; k < count && c.x[4]; k++) {'
    start = binds.index('void bind_ranges(')
    end = binds.index('\n}', start)
    range_binding = binds[start:end]
    if range_binding.count('        record(c.x[0], cmd);') != 1 or anchor not in range_binding:
        raise ValueError('unexpected staged BindUniformBuffers implementation')
    changed = insert(range_binding, '        record(c.x[0], cmd);', '        native_wave_trace_uniform(c, cmd);')
    binds = binds[:start] + changed + binds[end:]
    output.mkdir(parents=True)
    for header in REQUIRED_HEADERS:
        shutil.copyfile(parent / header, output / header)
    for header in OPTIONAL_HEADERS:
        if (draw_file.parent / header).is_file():
            shutil.copyfile(draw_file.parent / header, output / header)
    shutil.copyfile(HERE / 'native_wave_source.h', output / 'native_wave_source.h')
    for file, text in ((FILE, guest), ('nvn_draw.cpp', host), ('nvn_state.cpp', state), ('nvn_binds.cpp', binds)):
        destination = output / file
        destination.write_text(text, encoding='utf-8')
        mapping[file] = str(destination)
    (output / 'mapping.json').write_text(json.dumps(mapping, indent=2) + '\n', encoding='utf-8')


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--game', type=Path, default=PRIVATE / 'game')
    parser.add_argument('--generated-main', type=Path, default=PRIVATE / 'handoff-camera/gen/main')
    parser.add_argument('--parent', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    try:
        generate(args.game.resolve(), args.generated_main.resolve(), args.parent.resolve(), args.output.resolve())
    except (OSError, ValueError, KeyError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
