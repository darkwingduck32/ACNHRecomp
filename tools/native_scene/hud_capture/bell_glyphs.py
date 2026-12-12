"""Register the Bells atlas slot for an on-demand native launch."""
from argparse import ArgumentParser
import json
from pathlib import Path
import shutil

from .atlas import SEURAT
from .bell_assets import read_bell_layout
from .layout import _layout, _sarc_member
from .text import _composite
from ..reference_capture.overlay import insert


def build(romfs: Path, output: Path, slot: int):
    report = read_bell_layout(romfs)
    _, blob, arc, size = _layout(romfs, report['part'])
    start, length = _sarc_member(blob, arc, size, 'fcpx/SystemB_00.bfcpx')
    design_size, fallback = _composite(bytes(blob[start:start + length]))
    if design_size != 48 or fallback[:2] != ('ParkExt.bfttf', SEURAT):
        raise ValueError('unexpected local Bells glyph resources')
    if not 0 <= slot < 65536:
        raise ValueError('Bells atlas slot exceeds the catalog range')
    output.mkdir(parents=True, exist_ok=True)
    (output / 'live-bell-atlas-slot.txt').write_text(f'{slot}\n', encoding='ascii')
    (output / 'live_bell_catalog.h').write_text(
        f'inline constexpr uint32_t bell_texture = {slot};\n', encoding='ascii')


def install(output: Path, catalog: Path):
    mapping = json.loads((output / 'mapping.json').read_text(encoding='utf-8'))
    unit = Path(mapping['code_054.cpp'])
    text = insert(unit.read_text(encoding='utf-8'), '    native_dialogue::observe(x19, NXB);',
                  '    native_bell::observe(x19, NXB);', after=True)
    unit.write_text('#include "native_bell.h"\n' + text, encoding='utf-8')
    for name in ('native_bell.h', 'bell_number_layout.h'):
        shutil.copyfile(Path(__file__).with_name(name), output / name)
    shutil.copyfile(catalog / 'live_bell_catalog.h', output / 'live_bell_catalog.h')


if __name__ == '__main__':
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('romfs', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--slot', required=True, type=int)
    args = parser.parse_args()
    build(args.romfs, args.output, args.slot)
