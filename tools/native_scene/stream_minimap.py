"""Compose and cache a native minimap from a live island layout revision."""
import argparse
from hashlib import file_digest, sha256
from pathlib import Path
from subprocess import CalledProcessError
import sys

from .hud_capture import minimap_icons
from .hud_capture.minimap import HEIGHT, TILE_FORMAT, WIDTH, IslandLayout, Tile, read_unit_models
from .hud_capture.minimap_atlas import IDENTITY, PROJECTION, WHITE, compose_layout_atlas, layout_fingerprint
from .shoreline.selection import SAVE_ACRE_ARRAY, decode_acre_parts, pick_shoreline_acres
from .snapshot import Instance, Mesh, Scene, Texture, write_snapshot
from .terrain_material.road_assets import selected_roads


def decode_layout(source):
    data = source.read_bytes()
    tile_size = WIDTH * HEIGHT * TILE_FORMAT.size
    if len(data) != tile_size + SAVE_ACRE_ARRAY.size:
        raise ValueError('invalid live island layout size')
    tiles = tuple(Tile(*row) for row in TILE_FORMAT.iter_unpack(data[:tile_size]))
    if any(tile.rotation > 3 or tile.road_rotation > 3 for tile in tiles):
        raise ValueError('invalid live island tile rotation')
    return IslandLayout(SAVE_ACRE_ARRAY.unpack_from(data, tile_size), tiles)


def render(source, romfs, untiler, cache):
    layout = decode_layout(source)
    digest = sha256(b'ACNH minimap v2\0' + layout_fingerprint(layout).encode('ascii'))
    selector_path = romfs / 'Bcsv/FieldOutsideParts.bcsv'
    acres = pick_shoreline_acres(layout.outside_acres, decode_acre_parts(selector_path.read_bytes()))
    archives = {f'Model/{acre.archive}.Nin_NX_NVN.zs' for acre in acres}
    road_parameters = 'Bcsv/FieldLandMakingUnitModelParam.bcsv'
    roads = selected_roads(layout.tiles, read_unit_models((romfs / road_parameters).read_bytes()))
    if roads:
        archives.add('Model/FldUnit.Nin_NX_NVN.zs')
        archives.update(f'Model/FldUnitRoad{family}.Nin_NX_NVN.zs' for family in roads.values())
    for name in (road_parameters, 'Bcsv/FieldOutsideParts.bcsv',
                 'Layout/MapMini.Nin_NX_NVN.zs', 'Layout/LMapMini.Nin_NX_NVN.zs', *sorted(archives)):
        with (romfs / name).open('rb') as stream:
            digest.update(file_digest(stream, 'sha256').digest())
    cache.mkdir(parents=True, exist_ok=True)
    result = cache / ('map-' + digest.hexdigest() + '.nxs')
    if result.is_file():
        print('live minimap disk hit', layout_fingerprint(layout), flush=True)
        return result
    atlas, _, _ = compose_layout_atlas(layout, romfs, untiler, cache, geography=True)
    texture = Texture(*atlas.size, atlas.tobytes(), clamp=True)
    # Reuse the snapshot reader for the texture payload. The viewer uploads only the atlas.
    triangle = Mesh(((2, 2, 0), (3, 2, 0), (2, 3, 0)), (0, 1, 2))
    scene = Scene(1, 1, PROJECTION, (triangle,), (Instance(0, WHITE, IDENTITY),), (texture,))
    write_snapshot(result, scene)
    print('live minimap decoded', layout_fingerprint(layout), flush=True)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ('input', 'romfs', 'untiler', 'cache', 'result'):
        parser.add_argument('--' + option, type=Path, required=True)
    args = parser.parse_args()
    try:
        path = render(args.input, args.romfs, args.untiler, args.cache)
    except (OSError, ValueError) as error:
        parser.exit(1, f'live minimap rejected: {error}\n')
    keys = [path.stem.removeprefix('map-')]
    try:
        icons = minimap_icons.render(args.romfs, args.untiler, args.cache)
        keys.append(icons.stem.removeprefix('map-icons-'))
    except (OSError, ValueError, CalledProcessError) as error:
        print(f'live minimap icons unavailable: {error}', file=sys.stderr, flush=True)
    args.result.write_text('\n'.join(keys) + '\n', encoding='ascii')


if __name__ == '__main__':
    main()
