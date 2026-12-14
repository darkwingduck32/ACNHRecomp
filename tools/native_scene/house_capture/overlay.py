"""Generate a private overlay for the 3.0.3 live house body placement observation."""
from argparse import ArgumentParser
import json
from pathlib import Path
import shutil

from ..reference_capture.overlay import ROOT, in_function, insert, verify_inputs


HERE = Path(__file__).resolve().parent
SITE = 0x2967D38
INSTRUCTIONS = {SITE: 0xD63F0100, 0x6024D4: 0xBD027800, 0x6024DC: 0xBD027C00, 0x6024E4: 0xBD028000, 0x602478: 0xBD002D00,
                0x63C208: 0x94C9B69E, 0x38D6DAC: 0x97275961}


def overlay_house(text):
    statement = ('    native_house_capture::live_root(x19,nx::ld<uint64_t>(x31+0x10),'
                 'x0,x1,x8,NXB);')
    text = insert(text, f'x30 = NXB + {SITE + 4:#x}ull;', statement)
    return '#include "native_house_capture.h"\n' + text


def overlay_matrix(text):
    text = in_function(text, '006021A4', lambda body: insert(
        body, '// str s0, [x8, #0x2c]', '    native_house_capture::live_matrix(x0,x8,NXB);', after=True))
    return '#include "native_house_capture.h"\n' + text


def overlay_door_scope(text):
    marker = 'x30 = NXB + 0x63c20cull;'
    text = insert(text, marker, '    { native_house_capture::DoorMatrixScope native_door_scope(x19,x20,NXB);')
    text = insert(text, marker, '    }', after=True)
    return '#include "native_house_capture.h"\n' + text


def overlay_door_bones(text):
    text = insert(text, 'x30 = NXB + 0x38d6db0ull;',
                  '    native_house_capture::door_bones(x19);', after=True)
    return '#include "native_house_capture.h"\n' + text


TRANSFORMS = {'code_904.cpp': overlay_house, 'code_131.cpp': overlay_matrix,
              'code_136.cpp': overlay_door_scope, 'code_1241.cpp': overlay_door_bones}


def generate(exefs, analysis, generated, terrain_overlay):
    verify_inputs(exefs, analysis)
    with analysis.open('rb') as stream:
        for address, expected in INSTRUCTIONS.items():
            stream.seek(address)
            if int.from_bytes(stream.read(4), 'little') != expected:
                raise ValueError(f'unexpected house capture instruction at {address:#x}')
    path = terrain_overlay / 'mapping.json'
    mapping = json.loads(path.read_text(encoding='utf-8'))
    if overlap := mapping.keys() & TRANSFORMS.keys():
        raise ValueError(f'overlay already replaces {sorted(overlap)}')
    sources = {name: transform((generated / name).read_text(encoding='utf-8'))
               for name, transform in TRANSFORMS.items()}
    shutil.copyfile(HERE / 'native_house_capture.h', terrain_overlay / 'native_house_capture.h')
    for name, text in sources.items():
        output = terrain_overlay / name
        output.write_text(text, encoding='utf-8')
        mapping[name] = str(output)
    path.write_text(json.dumps(mapping, indent=2), encoding='utf-8')


def generate_live(exefs, analysis, generated, overlay, catalog):
    verify_inputs(exefs, analysis)
    with analysis.open('rb') as stream:
        for address in (0x602478, 0x63C208, 0x38D6DAC):
            stream.seek(address)
            if int.from_bytes(stream.read(4), 'little') != INSTRUCTIONS[address]:
                raise ValueError(f'unexpected live house instruction at {address:#x}')
    if not catalog.is_file() or not (overlay / 'live_render.h').is_file():
        raise ValueError('live house overlay requires the catalog and live scene headers')

    def roof_and_door(text):
        marker = 'x30 = NXB + 0x63c20cull;'
        text = insert(text, marker, '    { native_house_live::DoorScope door_scope(x19,x20,NXB);')
        return insert(text, marker, '    }\n    native_house_live::observe_roof(x19,x20,x21,NXB);', after=True)

    transforms = (
        ('code_131.cpp', lambda text: in_function(text, '006021A4', lambda body: insert(
            body, '// str s0, [x8, #0x2c]', '    native_house_live::observe_wall(x0,x8,NXB);', after=True))),
        ('code_136.cpp', roof_and_door),
        ('code_1241.cpp', lambda text: insert(
            text, 'x30 = NXB + 0x38d6db0ull;', '    native_house_live::observe_door(x19);', after=True)),
    )
    path = overlay / 'mapping.json'
    mapping = json.loads(path.read_text(encoding='utf-8'))
    prepared = {}
    for name, transform in transforms:
        source = Path(mapping[name]) if name in mapping else generated / name
        text = source.read_text(encoding='utf-8')
        if 'native_house_live.h' in text:
            raise ValueError('live house overlay is already installed')
        prepared[name] = '#include "native_house_live.h"\n' + transform(text)
    for name, text in prepared.items():
        dest = overlay / name
        dest.write_text(text, encoding='utf-8')
        mapping[name] = str(dest)
    shutil.copyfile(HERE / 'native_house_live.h', overlay / 'native_house_live.h')
    dest = overlay / 'live_house_catalog.h'
    if catalog.resolve() != dest.resolve():
        shutil.copyfile(catalog, dest)
    path.write_text(json.dumps(mapping, indent=2), encoding='utf-8')


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--exefs-main', required=True, type=Path)
    parser.add_argument('--analysis-main', required=True, type=Path)
    parser.add_argument('--generated-main', required=True, type=Path)
    parser.add_argument('--terrain-overlay', required=True, type=Path)
    parser.add_argument('--live-catalog', type=Path, help='Install the raw-free house collector with the generated catalog')
    args = parser.parse_args()
    output = args.terrain_overlay.resolve()
    if not output.is_relative_to(ROOT / 'private'):
        parser.error('house capture requires a private terrain overlay')
    try:
        if args.live_catalog is None:
            generate(args.exefs_main, args.analysis_main, args.generated_main, output)
        else:
            generate_live(args.exefs_main, args.analysis_main, args.generated_main, output, args.live_catalog)
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
