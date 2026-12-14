"""Add the bounded minimap observation to an existing private capture overlay."""
import argparse
import json
from pathlib import Path
import shutil

from ..reference_capture.overlay import ROOT, in_function, insert, verify_inputs

HERE = Path(__file__).resolve().parent
SITES = (
    ('code_1008.cpp', '02E25E38', 0x2E25F08, 0xF9000269, '// str x9, [x19]',
     'native_minimap_capture::reset(x19);'),
    ('code_1008.cpp', '02E26F04', 0x2E2703C, 0xD63F0100, 'x30 = NXB + 0x2e27040ull;',
     'native_minimap_capture::selection(x19,x20,vr8.u32[0],NXB);'),
    ('code_1008.cpp', '02E27100', 0x2E27114, 0xAA0003F3, '// mov x19, x0',
     'native_minimap_capture::page(x19,NXB,2,0x2e27114);'),
    ('code_1008.cpp', '02E27100', 0x2E2729C, 0xD63F0100, 'x30 = NXB + 0x2e272a0ull;',
     'native_minimap_capture::page(x19,NXB,uint32_t(x0)&1u,0x2e2729c);'),
    ('code_1008.cpp', '02E27100', 0x2E27208, 0xB828792A, 'L_2E27208:;',
     'native_minimap_capture::hiding(x19,NXB,0x2e27208);'),
    ('code_1008.cpp', '02E27100', 0x2E272C0, 0xF9410A60, 'L_2E272C0:;',
     'native_minimap_capture::hiding(x19,NXB,0x2e272c0);'),
    ('code_1008.cpp', '02E27318', 0x2E27318, 0xF9410800, 'uint64_t x0 = c.x[0]',
     'native_minimap_capture::hiding(x0,NXB,0x2e27318);'),
    ('code_1008.cpp', '02E27388', 0x2E27388, 0xF9410800, 'uint64_t x0 = c.x[0]',
     'native_minimap_capture::hiding(x0,NXB,0x2e27388);'),
    ('code_054.cpp', '0027D4C0', 0x27D6E8, 0x39017268, '// strb w8, [x19, #0x5c]',
     'native_minimap_capture::solved(x19,x20);'),
)


def generate(exefs, analysis, generated, output, *, live=False):
    verify_inputs(exefs, analysis)
    with analysis.open('rb') as stream:
        for _, _, address, expected, _, _ in SITES:
            stream.seek(address)
            if int.from_bytes(stream.read(4), 'little') != expected:
                raise ValueError(f'unexpected minimap witness instruction {address:#x}')
    mapping_file = output / 'mapping.json'
    mapping = json.loads(mapping_file.read_text(encoding='utf-8'))
    patches = {}
    for file, entry, _, _, marker, call in SITES:
        if file not in patches:
            source = Path(mapping.get(file, generated / file))
            patches[file] = source.read_text(encoding='utf-8-sig')
            if 'native_minimap_capture.h' in patches[file]:
                raise ValueError('minimap witness is already installed')
        patches[file] = in_function(patches[file], entry,
                                    lambda body: insert(body, marker, '    ' + call, after=True))
    for file, text in patches.items():
        destination = output / file
        enable = '#define NX_COMPILED_NATIVE_LIVE_MINIMAP\n' if live else ''
        destination.write_text(enable + '#include "native_minimap_capture.h"\n' + text, encoding='utf-8')
        mapping[file] = str(destination)
    shutil.copyfile(HERE / 'native_minimap_capture.h', output / 'native_minimap_capture.h')
    if live:
        shutil.copyfile(HERE / 'native_full_map.h', output / 'native_full_map.h')
        shutil.copyfile(HERE / 'native_minimap_live.h', output / 'native_minimap_live.h')
        shutil.copyfile(HERE.parent / 'minimap_infrastructure.h', output / 'minimap_infrastructure.h')
    mapping_file.write_text(json.dumps(mapping, indent=2), encoding='utf-8')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--exefs-main', required=True, type=Path)
    parser.add_argument('--analysis-main', required=True, type=Path)
    parser.add_argument('--generated-main', required=True, type=Path)
    parser.add_argument('--terrain-overlay', required=True, type=Path)
    parser.add_argument('--live', action='store_true')
    args = parser.parse_args()
    output = args.terrain_overlay.resolve()
    if not output.is_relative_to(ROOT / 'private'):
        parser.error('minimap capture requires a private overlay')
    try:
        generate(args.exefs_main, args.analysis_main, args.generated_main, output, live=args.live)
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
