"""Install the bounded 3.0.3 outdoor clock observation in a private overlay."""
from argparse import ArgumentParser
import json
from pathlib import Path
import shutil

from ..reference_capture.overlay import ROOT, in_function, insert, verify_inputs


HERE = Path(__file__).resolve().parent
SITES = (
    ('code_1043.cpp', 0x2FC9C28, 0x39087E75,
     '// strb w21, [x19, #0x21f]', 'native_hud_capture::date(x19,NXB);'),
    ('code_1006.cpp', 0x2E0D5D0, 0xF94002E8,
     'L_2E0D5D0:;', 'native_hud_capture::visibility(x19,NXB);'),
)


def generate(exefs, analysis, generated, output, *, solved_panes=False, live_catalog=None):
    verify_inputs(exefs, analysis)
    sites = SITES
    if solved_panes or live_catalog is not None:
        sites += (('code_054.cpp', 0x27D6E8, 0x39017268,
                   '// strb w8, [x19, #0x5c]', 'native_hud_capture::solved_pane(x19,x20,NXB);'),
                  ('code_055.cpp', 0x289788, 0x97FFFF21,
                   '// bl #0x28940c', 'native_hud_capture::solved_pane(x19,x20,NXB,x31+0x90);'))
    with analysis.open('rb') as stream:
        for _, address, expected, _, _ in sites:
            stream.seek(address)
            if int.from_bytes(stream.read(4), 'little') != expected:
                raise ValueError(f'unexpected outdoor clock instruction {address:#x}')
    mapping_file = output / 'mapping.json'
    mapping = json.loads(mapping_file.read_text(encoding='utf-8'))
    patches = {}
    for file, address, _, marker, call in sites:
        source = Path(mapping[file]) if file in mapping else generated / file
        text = source.read_text(encoding='utf-8')
        if 'native_clock_capture.h' in text:
            raise ValueError('outdoor clock observer is already installed')
        if address == 0x27D6E8:
            patches[file] = in_function(
                text, '0027D4C0', lambda body: insert(body, marker, '    ' + call, after=True))
        elif address == 0x289788:
            patches[file] = in_function(
                text, '00289614', lambda body: insert(body, marker, '    ' + call))
        else:
            patches[file] = insert(text, marker, '    ' + call, after=True)
    for file, text in patches.items():
        dest = output / file
        flag = '#define NX_COMPILED_NATIVE_LIVE_CLOCK\n' if live_catalog is not None else ''
        dest.write_text(flag + '#include "native_clock_capture.h"\n' + text, encoding='utf-8')
        mapping[file] = str(dest)
    shutil.copyfile(HERE / 'native_clock_capture.h', output / 'native_clock_capture.h')
    if live_catalog is not None:
        shutil.copyfile(HERE / 'native_clock_live.h', output / 'native_clock_live.h')
        shutil.copyfile(live_catalog, output / 'live_clock_catalog.h')
    mapping_file.write_text(json.dumps(mapping, indent=2), encoding='utf-8')


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--exefs-main', required=True, type=Path)
    parser.add_argument('--analysis-main', required=True, type=Path)
    parser.add_argument('--generated-main', required=True, type=Path)
    parser.add_argument('--terrain-overlay', required=True, type=Path)
    parser.add_argument('--solved-panes', action='store_true')
    args = parser.parse_args()
    output = args.terrain_overlay.resolve()
    if not output.is_relative_to(ROOT / 'private'):
        parser.error('HUD capture requires a private overlay')
    try:
        generate(args.exefs_main, args.analysis_main, args.generated_main, output,
                 solved_panes=args.solved_panes)
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
