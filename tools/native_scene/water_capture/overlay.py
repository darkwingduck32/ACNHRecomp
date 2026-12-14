"""Add water records to an existing private ACNH 3.0.3 terrain capture overlay."""
from argparse import ArgumentParser
import json
from pathlib import Path
import shutil

from ..reference_capture.overlay import ROOT, insert, verify_inputs


HERE = Path(__file__).resolve().parent
SOURCE = 'code_452.cpp'
FIXED_SITES = {
    0x14b1770: 0xd63f0100,
    0x14b1820: 0x94a94b14,
    0x14b60f8: 0xd63f0100,
    0x14b64d4: 0xd63f0100,
    0x14b68b4: 0xd63f0100,
    0x14b6c94: 0xd63f0100,
    0x14b2e84: 0x9402dedb,
}
DRAW_REGS = (
    (0x14b60f8, 'x28', 'x26', 'x20'),
    (0x14b64d4, 'x26', 'x21', 'x25'),
    (0x14b68b4, 'x26', 'x21', 'x25'),
    (0x14b6c94, 'x26', 'x21', 'x25'),
)


def overlay_water(text, *, live=False):
    text = insert(text, 'void main_014B1670(nx::CPU& NX_RESTRICT c) {',
                  '    const uint64_t water_owner = c.x[0];', after=True)
    text = insert(text, 'x30 = NXB + 0x14b1824ull;',
                  '    native_water_capture::published(water_owner,x23,x31,x27);', after=True)
    if live:
        text = insert(text, 'x30 = NXB + 0x14b1774ull;',
                      '    native_water_live::observe(x19,x23,x31);')
    for surface_class, (site, slot, records, mesh) in enumerate(DRAW_REGS):
        statement = (f'    native_water_capture::accepted(x19,{slot},{records},{mesh},'
                     f'{site:#x},{surface_class},x1,x2,x3);')
        text = insert(text, f'x30 = NXB + {site + 4:#x}ull;', statement)
    includes = '#include "native_water_capture.h"\n'
    if live:
        includes += '#include "native_water_live.h"\n'
    return includes + text


def generate(exefs, analysis, generated, terrain_overlay, *, live=False):
    verify_inputs(exefs, analysis)
    with analysis.open('rb') as stream:
        for address, expected in FIXED_SITES.items():
            stream.seek(address)
            if int.from_bytes(stream.read(4), 'little') != expected:
                raise ValueError(f'unexpected water capture instruction at {address:#x}')
    path = terrain_overlay / 'mapping.json'
    mapping = json.loads(path.read_text(encoding='utf-8'))
    if SOURCE in mapping:
        raise ValueError(f'overlay already replaces {SOURCE}')
    output = terrain_overlay / SOURCE
    if live and not (terrain_overlay / 'live_window.h').is_file():
        raise ValueError('prepare the live terrain overlay before adding direct river input')
    text = overlay_water((generated / SOURCE).read_text(encoding='utf-8'), live=live)
    shutil.copyfile(HERE / 'native_water_capture.h', terrain_overlay / 'native_water_capture.h')
    if live:
        shutil.copyfile(HERE / 'native_water_live.h', terrain_overlay / 'native_water_live.h')
    output.write_text(text, encoding='utf-8')
    mapping[SOURCE] = str(output)
    path.write_text(json.dumps(mapping, indent=2), encoding='utf-8')


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--exefs-main', required=True, type=Path)
    parser.add_argument('--analysis-main', required=True, type=Path)
    parser.add_argument('--generated-main', required=True, type=Path)
    parser.add_argument('--terrain-overlay', required=True, type=Path)
    parser.add_argument('--live', action='store_true')
    args = parser.parse_args()
    output = args.terrain_overlay.resolve()
    if not output.is_relative_to(ROOT / 'private'):
        parser.error('water capture requires a private terrain overlay')
    try:
        generate(args.exefs_main, args.analysis_main, args.generated_main, output, live=args.live)
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
