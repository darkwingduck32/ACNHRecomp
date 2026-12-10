"""Compose an optional pre-encoding resident expression binding witness."""
from argparse import ArgumentParser
import json
from pathlib import Path
import shutil

from ..reference_capture.overlay import ROOT, in_function, insert, verify_inputs


HERE = Path(__file__).resolve().parent
SITE = 0x1564AD0


def patch_site(exefs, analysis, generated, output, mapping, *, live=False):
    verify_inputs(exefs, analysis)
    with analysis.open('rb') as stream:
        stream.seek(SITE)
        if int.from_bytes(stream.read(4), 'little') != 0xF83C6988:
            raise ValueError('unexpected pre-encoding face texture bind instruction')
    file = 'code_467.cpp'
    source = Path(mapping[file]) if file in mapping else generated / file
    flag = ',true' if live else ''
    text = in_function(source.read_text(encoding='utf-8'), '01564990', lambda body: insert(
        body, '// str x8, [x12, x28]', f'    native_face_binding_probe::observe(x22,x0,uint32_t(x23){flag});',
        after=True))
    destination = output / file
    destination.write_text('#include "native_face_binding_probe.h"\n' + text, encoding='utf-8')
    shutil.copyfile(HERE / 'native_face_binding_probe.h', output / 'native_face_binding_probe.h')
    mapping[file] = str(destination)


def enable_capture(output):
    capture = output / 'native_player_capture.h'
    header = capture.read_text(encoding='utf-8')
    if 'native_face_binding_probe.h' in header:
        raise ValueError('resident expression probe is already installed')
    header = insert(header, '#include "native_capture.h"', '#include "native_face_binding_probe.h"', after=True)
    header = insert(header, 'publish_cheek(leaf, component);',
                    '            native_face_binding_probe::publish(leaf);', after=True)
    capture.write_text(header, encoding='utf-8')


def generate(exefs, analysis, generated, output):
    mapping_file = output / 'mapping.json'
    mapping = json.loads(mapping_file.read_text(encoding='utf-8'))
    patch_site(exefs, analysis, generated, output, mapping)
    enable_capture(output)
    mapping_file.write_text(json.dumps(mapping, indent=2), encoding='utf-8')


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--exefs-main', required=True, type=Path)
    parser.add_argument('--analysis-main', required=True, type=Path)
    parser.add_argument('--generated-main', required=True, type=Path)
    parser.add_argument('--terrain-overlay', required=True, type=Path)
    args = parser.parse_args()
    output = args.terrain_overlay.resolve()
    if not output.is_relative_to(ROOT / 'private'):
        parser.error('face binding probe requires a private overlay')
    try:
        generate(args.exefs_main, args.analysis_main, args.generated_main, output)
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
