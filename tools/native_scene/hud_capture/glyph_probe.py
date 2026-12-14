"""Add an optional pre-encoding glyph-buffer witness to a solved clock overlay."""
from argparse import ArgumentParser
import json
from pathlib import Path
import shutil

from ..reference_capture.overlay import ROOT, in_function, insert, verify_inputs


SITE = 0x28984C
HERE = Path(__file__).resolve().parent


def generate(exefs, analysis, output):
    verify_inputs(exefs, analysis)
    with analysis.open('rb') as stream:
        stream.seek(SITE)
        if int.from_bytes(stream.read(4), 'little') != 0x97FF1B99:
            raise ValueError('unexpected clock glyph buffer handoff')
    mapping_file = output / 'mapping.json'
    mapping = json.loads(mapping_file.read_text(encoding='utf-8'))
    source = Path(mapping['code_055.cpp'])
    text = source.read_text(encoding='utf-8')
    if 'native_clock_capture.h' not in text or 'native_clock_glyph_probe.h' in text:
        raise ValueError('expected an unmodified solved-panes overlay')
    text = in_function(text, '00289614', lambda body: insert(
        body, '// bl #0x2506b0', '    native_hud_capture::glyphs(x19,x0,NXB);'))
    dest = output / 'code_055_glyphs.cpp'
    dest.write_text(text.replace('#include "native_clock_capture.h"', '#include "native_clock_glyph_probe.h"', 1),
                    encoding='utf-8')
    shutil.copyfile(HERE / 'native_clock_glyph_probe.h', output / 'native_clock_glyph_probe.h')
    mapping['code_055.cpp'] = str(dest)
    mapping_file.write_text(json.dumps(mapping, indent=2), encoding='utf-8')


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--exefs-main', required=True, type=Path)
    parser.add_argument('--analysis-main', required=True, type=Path)
    parser.add_argument('--terrain-overlay', required=True, type=Path)
    args = parser.parse_args()
    output = args.terrain_overlay.resolve()
    if not output.is_relative_to(ROOT / 'private'):
        parser.error('HUD glyph probe requires a private overlay')
    try:
        generate(args.exefs_main, args.analysis_main, output)
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
