"""Compose a privately isolated witness for the authored mGrass edge blend."""
from argparse import ArgumentParser
import json
from pathlib import Path

from ..reference_capture import overlay as reference
from . import overlay as grass

HERE = Path(__file__).resolve().parent
SITES = (('code_463.cpp', '0153B670', 0x153E23C, 0xBD039EA0,
          '// str s0, [x21, #0x39c]', 'native_grass_edge::capture<0, native_grass_edge::author_site>(x21,NXB,x19);', True),
         ('code_462.cpp', '0152D700', 0x152E9B4, 0x94A756AF,
          'x30 = NXB + 0x152e9b8ull;', 'native_grass_edge::pack(x19,NXB,x22,x0,x1,x2);', False),
         ('code_1245.cpp', '039052E0', 0x39052E0, 0xD103C3FF,
          'void main_039052E0(nx::CPU& NX_RESTRICT c) {', 'native_grass_edge::before_pass(c,NXB);', True))
PACK_PATH = {0x152E958: 0xBD439E68, 0x152E9A4: 0x7942C2E8}


def generate(exefs, analysis, generated, base, output):
    """Stage only the added witness files and share the parent overlay inputs."""
    base, output = base.resolve(), output.resolve()
    if base == output or output.exists() or not all(p.is_relative_to(reference.ROOT / 'private') for p in (base, output)):
        raise ValueError('choose a fresh private child overlay')
    grass.verify(exefs, analysis)
    pins = {**PACK_PATH, **{address: word for _, _, address, word, _, _, _ in SITES}}
    with analysis.open('rb') as stream:
        for address, word in pins.items():
            stream.seek(address)
            if int.from_bytes(stream.read(4), 'little') != word:
                raise ValueError(f'unexpected grass edge witness site {address:#x}')
    mapping = json.loads((base / 'mapping.json').read_text(encoding='utf-8'))
    capture = (base / 'native_capture.h').resolve(strict=True)
    grass_header = (base / 'grass_observe.h').resolve(strict=True)
    output.mkdir(parents=True)
    for unit, entry, _, _, marker, call, after in SITES:
        source = Path(mapping.get(unit, generated / unit)).resolve()
        text = grass.copied_source(source, output)
        includes = (f'#include "{capture.as_posix()}"\n#include "{grass_header.as_posix()}"\n'
                    '#include "grass_edge_observe.h"\n')
        text = reference.in_function(text, entry,
                                     lambda body: reference.insert(body, marker, '    '+call, after=after))
        target = output / unit
        target.write_text(includes+text, encoding='utf-8')
        mapping[unit] = str(target)
    header = (HERE / 'grass_edge_observe.h').read_text(encoding='ascii')
    (output / 'grass_edge_observe.h').write_text(
        header.replace('#include "grass_observe.h"', f'#include "{grass_header.as_posix()}"'), encoding='ascii')
    (output / 'mapping.json').write_text(json.dumps(mapping, indent=2)+'\n', encoding='utf-8')


def main():
    parser = ArgumentParser(description=__doc__)
    for key in ('exefs-main', 'analysis-main', 'generated-main', 'grass-overlay', 'output'):
        parser.add_argument('--'+key, required=True, type=Path)
    args = parser.parse_args()
    generate(args.exefs_main, args.analysis_main, args.generated_main, args.grass_overlay, args.output)


if __name__ == '__main__':
    main()
