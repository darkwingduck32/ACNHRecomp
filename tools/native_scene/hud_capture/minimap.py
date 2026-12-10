"""Extract private minimap terrain inputs and an authored layout manifest."""
import argparse
from collections import Counter
from dataclasses import asdict, dataclass
from pathlib import Path
import json
import re
from struct import Struct, unpack_from

from ..shoreline.selection import (
    ACRES_HIGH, ACRES_WIDE, SAVE_HEADER_TAG, _key_material, decode_acre_parts, pick_shoreline_acres,
    read_outside_acres,
)
from .animation import read_animation
from .layout import _layout, _layout_blocks, _panes, _sarc_member

WIDTH = 112
HEIGHT = 96
TILE_OFFSET = 0x30AB00
TILE_FORMAT = Struct('<7H')
TILE_BYTES = WIDTH * HEIGHT * TILE_FORMAT.size


@dataclass(frozen=True)
class Tile:
    model: int
    variation: int
    rotation: int
    road_model: int
    road_variation: int
    road_rotation: int
    elevation: int


def read_terrain(device_save: Path) -> tuple[Tile, ...]:
    """Read the supported 3.0.3 LandMakingMap, indexed as x * HEIGHT + y."""
    from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes

    with (device_save / 'mainHeader.dat').open('rb') as source:
        header = source.read(0x300)
    if len(header) != 0x300 or unpack_from('<II4H', header) != SAVE_HEADER_TAG:
        raise ValueError('unsupported ACNH main save header revision')
    with (device_save / 'main.dat').open('rb') as source:
        source.seek(TILE_OFFSET)
        encrypted = source.read(TILE_BYTES)
    if len(encrypted) != TILE_BYTES:
        raise ValueError('truncated ACNH LandMakingMap')
    words = unpack_from('<128I', header, 0x100)
    counter = (int.from_bytes(_key_material(words, 2), 'big') + TILE_OFFSET // 16) % (1 << 128)
    decryptor = Cipher(algorithms.AES(_key_material(words, 0)),
                       modes.CTR(counter.to_bytes(16, 'big'))).decryptor()
    clear = decryptor.update(encrypted) + decryptor.finalize()
    tiles = tuple(Tile(*row) for row in TILE_FORMAT.iter_unpack(clear))
    if any(tile.rotation > 3 or tile.road_rotation > 3 for tile in tiles):
        raise ValueError('unsupported terrain or road rotation in LandMakingMap')
    return tiles


@dataclass(frozen=True)
class IslandLayout:
    outside_acres: tuple[int, ...]
    tiles: tuple[Tile, ...]

    def __post_init__(self):
        if len(self.outside_acres) != ACRES_WIDE * ACRES_HIGH or len(self.tiles) != WIDTH * HEIGHT:
            raise ValueError('unexpected island layout extent')


def read_island_layout(device_save: Path) -> IslandLayout:
    return IslandLayout(read_outside_acres(device_save), read_terrain(device_save))


def read_unit_models(data: bytes) -> dict[int, str]:
    """Join a saved terrain model selector to the authored model parameter name."""
    if len(data) < 364:
        raise ValueError('truncated FieldLandMakingUnitModelParam')
    count, size, fields, endian, version, magic = unpack_from('<IIHBB4s', data)
    if (size, fields, endian, version, magic) != (100, 42, 1, 1, b'VSCB') or 364 + count * size != len(data):
        raise ValueError('unsupported FieldLandMakingUnitModelParam layout')
    models = {}
    for offset in range(364, len(data), size):
        row_start = unpack_from('<I', data, offset)[0]
        selector = unpack_from('<H', data, offset + 32)[0]
        name, nul, _ = data[offset + 68:offset + size].partition(b'\0')
        if row_start != offset or not nul or not re.fullmatch(rb'[A-Za-z0-9_]+', name) or selector in models:
            raise ValueError('invalid terrain model parameter row')
        models[selector] = name.decode('ascii')
    return models


def read_minimap_layout(romfs: Path) -> dict:
    page, archive, base, size = _layout(romfs, 'MapMini')
    child, *_ = _layout(romfs, 'LMapMini')

    def select(data, expected):
        panes = _panes(data)
        result = {}
        for name, parent in expected.items():
            matches = [pane for pane in panes if pane.name == name]
            if len(matches) != 1:
                raise ValueError(f'expected unique minimap pane {name}')
            pane = matches[0]
            observed = panes[pane.parent].name if pane.parent is not None else None
            if observed != parent:
                raise ValueError(f'unexpected parent of {name}')
            result[name] = dict(type=pane.type, parent=observed, flags=pane.flags,
                                alpha=pane.alpha, origin=pane.origin,
                                translation=pane.transform[0:3], rotation=pane.transform[3:6],
                                scale=pane.transform[6:8], extent=pane.transform[8:10])
        return result

    page_panes = select(page, {
        'RootPane': None, 'N_InOut_01': 'RootPane', 'N_InOut_00': 'N_InOut_01',
        'P_Base_00': 'N_InOut_00', 'W_Base_00': 'N_InOut_00',
        'L_MapMini_00': 'N_InOut_00', 'N_Sea_00': 'N_InOut_00',
        **{f'P_SeaPattern_{index:02d}': 'N_Sea_00' for index in range(6)},
    })
    child_panes = select(child, {
        'RootPane': None, 'N_InOut_00': 'RootPane', 'N_Scissor_00': 'N_InOut_00',
        'N_Capture_00': 'N_Scissor_00', 'P_Map_00': 'N_Capture_00',
        'P_Capture_00': 'N_Scissor_00', 'N_Line_00': 'N_InOut_00',
        **{f'P_LineSide_{index:02d}': 'N_Line_00' for index in range(5)},
        **{f'P_LineLength_{index:02d}': 'N_Line_00' for index in range(6)},
    })
    part, = [(offset, length) for kind, offset, length in _layout_blocks(page)
             if kind == b'prt1' and page[offset + 12:offset + 36].split(b'\0', 1)[0] == b'L_MapMini_00']
    offset, length = part
    if length < 0x69 or page[offset + 0x60:offset + length].split(b'\0', 1)[0] != b'LMapMini':
        raise ValueError('MapMini does not instantiate LMapMini')
    animations = {}
    for name in ('In', 'Out', 'MapPos'):
        offset, length = _sarc_member(archive, base, size, f'anim/MapMini_{name}.bflan')
        clip = read_animation(archive[offset:offset + length])
        if clip.name != name:
            raise ValueError(f'unexpected minimap animation tag for {name}')
        animations[name] = asdict(clip)
    return dict(MapMini=page_panes, LMapMini=child_panes, animations=animations)


def _terrain_family(name):
    if name == 'Base':
        return 'level'
    for prefix in ('River', 'Cliff', 'Fall'):
        if name.startswith(prefix):
            return prefix.lower()
    return 'other'


def build_fixture(device_save: Path, romfs: Path, output: Path) -> dict:
    """Write an independent diagnostic raster and lossless typed manifest."""
    return build_layout_fixture(read_island_layout(device_save), romfs, output)


def build_layout_fixture(island: IslandLayout, romfs: Path, output: Path) -> dict:
    """Write the diagnostic representation of an owned island layout snapshot."""
    report, pixels = rasterize_layout(island, romfs)
    write_layout_fixture(report, pixels, output)
    return report


def write_layout_fixture(report, pixels, output):
    output.mkdir(parents=True, exist_ok=True)
    (output / 'terrain.ppm').write_bytes(f'P6\n{WIDTH} {HEIGHT}\n255\n'.encode('ascii') + pixels)
    (output / 'minimap.json').write_text(json.dumps(report, separators=(',', ':')) + '\n', encoding='utf-8')


def rasterize_layout(island: IslandLayout, romfs: Path):
    """Return semantic map pixels and the authored layout used to place them."""
    tiles = island.tiles
    outside_ids = island.outside_acres
    bcsv = romfs / 'Bcsv'
    models = read_unit_models((bcsv / 'FieldLandMakingUnitModelParam.bcsv').read_bytes())
    acres = pick_shoreline_acres(outside_ids, decode_acre_parts((bcsv / 'FieldOutsideParts.bcsv').read_bytes()))
    used = {tile.model for tile in tiles}
    if missing := used - models.keys():
        raise ValueError(f'unknown saved terrain models {sorted(missing)}')
    terrain_names = {key: models[key] for key in sorted(used)}
    layout = read_minimap_layout(romfs)
    colors = {'river': (50, 130, 178), 'cliff': (123, 87, 63),
              'fall': (124, 206, 238), 'other': (209, 117, 178)}
    elevations = ((68, 116, 78), (100, 150, 89), (146, 180, 108))
    pixels = bytearray()
    families = Counter()
    for y in range(HEIGHT):
        for x in range(WIDTH):
            tile = tiles[x * HEIGHT + y]
            family = _terrain_family(models[tile.model])
            families[family] += 1
            if family == 'level':
                color = elevations[tile.elevation] if tile.elevation < len(elevations) else colors['other']
            else:
                color = colors[family]
            pixels.extend(color)
    report = dict(
        dimensions=[WIDTH, HEIGHT], tile_order='column-major (x * height + y)',
        tile_fields=list(Tile.__dataclass_fields__), model_names=terrain_names,
        dimensions_outside_acres=[ACRES_WIDE, ACRES_HIGH],
        outside_acre_ids=outside_ids,
        outside_acres=[asdict(acre) for acre in acres],
        layout=layout, family_counts=dict(families),
        elevation_counts=dict(Counter(tile.elevation for tile in tiles)),
        road_nonzero_tiles=sum(tile.road_model != 0 for tile in tiles),
        raster='semantic per-tile colors with elevation bands, interior only',
        tiles=[[tile.model, tile.variation, tile.rotation, tile.road_model,
                tile.road_variation, tile.road_rotation, tile.elevation] for tile in tiles],
    )
    return report, pixels


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--device-save', required=True, type=Path)
    parser.add_argument('--romfs', required=True, type=Path)
    parser.add_argument('--output', required=True, type=Path)
    args = parser.parse_args()
    result = build_fixture(args.device_save, args.romfs, args.output)
    print(json.dumps({key: result[key] for key in
                      ('dimensions', 'family_counts', 'elevation_counts', 'road_nonzero_tiles')}))


if __name__ == '__main__':
    main()
