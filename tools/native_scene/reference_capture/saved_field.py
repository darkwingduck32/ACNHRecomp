"""Recover authored terrain for a wide view of the same copied island save."""
from collections import defaultdict
from math import dist

from ..hud_capture.minimap import HEIGHT, WIDTH, read_terrain, read_unit_models
from ..hud_capture.minimap_geography import TILES_PER_ACRE, _shore_join
from ..shoreline.selection import ACRES_WIDE, ACRE_SPACING, decode_acre_parts, read_outside_acres
from ..snapshot import Instance
from ..water_capture.surface import RIVER_COLOR
from .live_assets import FIELD_GRASS_ARCHIVE, resident_sections


TILE_SIZE = ACRE_SPACING // TILES_PER_ACRE
ORIGIN = ACRE_SPACING + TILE_SIZE / 2
ELEVATION_SPACING = 15
QUARTER_TURNS = ((1, 0), (0, 1), (-1, 0), (0, -1))


def tile_transform(x, z, elevation, rotation):
    c, s = QUARTER_TURNS[rotation]
    return (c, 0, s, ORIGIN + x * TILE_SIZE,
            0, 1, 0, elevation * ELEVATION_SPACING,
            -s, 0, c, ORIGIN + z * TILE_SIZE)


def supplement_saved_field(device_save, romfs, catalog, live_instances, *, albedo=False, river_mesh=None):
    """Add missing terrain cells after checking live placements against the copied save.

    The saved field supplies the wide view. Live placements and river surfaces
    are retained where they are already present.
    """
    tiles = read_terrain(device_save)
    bcsv = romfs / 'Bcsv'
    names = read_unit_models((bcsv / 'FieldLandMakingUnitModelParam.bcsv').read_bytes())
    acres = read_outside_acres(device_save)
    coast_parts = decode_acre_parts((bcsv / 'FieldOutsideParts.bcsv').read_bytes())
    sections = resident_sections(catalog)
    slots = defaultdict(list)
    for mesh, section in enumerate(sections):
        if section.archive != FIELD_GRASS_ARCHIVE:
            slots[section.model].append(mesh)

    live_cells = set()
    live_surfaces = set()
    water_offsets = set()
    matched = 0
    for instance in live_instances:
        m = instance.model
        if instance.mesh == river_mesh:
            live_surfaces.add((m[3], m[11]))
            x, z = (round((m[i] - ACRE_SPACING) / TILE_SIZE) for i in (3, 11))
            if 0 <= x < WIDTH and 0 <= z < HEIGHT:
                tile = tiles[x * HEIGHT + z]
                if names[tile.model].startswith('River'):
                    water_offsets.add(round(m[7] - tile.elevation * ELEVATION_SPACING, 4))
        if instance.mesh >= len(sections) or sections[instance.mesh].archive == FIELD_GRASS_ARCHIVE:
            continue
        x, z = (round((m[i] - ORIGIN) / TILE_SIZE) for i in (3, 11))
        if not (0 <= x < WIDTH and 0 <= z < HEIGHT):
            continue
        if abs(ORIGIN + x * TILE_SIZE - m[3]) > 1e-4 or abs(ORIGIN + z * TILE_SIZE - m[11]) > 1e-4:
            continue
        tile = tiles[x * HEIGHT + z]
        model = f'{names[tile.model]}_{tile.variation}'
        if instance.mesh not in slots.get(model, ()) or dist(m, tile_transform(x, z, tile.elevation, tile.rotation)) > 1e-3:
            raise ValueError(f'live field placement differs from the copied save at tile {x}, {z}')
        live_cells.add((x, z))
        matched += 1
    if not live_cells:
        raise ValueError('the frame has no field positions that can verify the saved island')
    water_offset = next(iter(water_offsets)) if len(water_offsets) == 1 else None

    added = []
    terrain_cells = river_tiles = 0
    for i, tile in enumerate(tiles):
        x, z = divmod(i, HEIGHT)
        if (x, z) in live_cells:
            continue
        coast = acres[(z // TILES_PER_ACRE + 1) * ACRES_WIDE + x // TILES_PER_ACRE + 1]
        if coast and (coast_parts[coast].startswith('FldOutSea') or not _shore_join(x, z)):
            continue
        name = names[tile.model]
        model = f'{name}_{tile.variation}'
        if model not in slots:
            raise ValueError(f'saved field model {model} has no authored mesh in this catalog')
        transform = tile_transform(x, z, tile.elevation, tile.rotation)
        for mesh in slots[model]:
            color = (1, 1, 1, 1) if albedo and sections[mesh].albedo else sections[mesh].color
            added.append(Instance(mesh, color, transform))
        terrain_cells += 1
        if water_offset is not None and name.startswith('River'):
            left, top = transform[3] - TILE_SIZE / 2, transform[11] - TILE_SIZE / 2
            if (left, top) not in live_surfaces:
                water_height = transform[7] + water_offset
                water = (TILE_SIZE, 0, 0, left, 0, 1, 0, water_height, 0, 0, TILE_SIZE, top)
                added.append(Instance(river_mesh, RIVER_COLOR, water))
                river_tiles += 1
    # Cells are disjoint. Sharing a batch by catalog mesh keeps distant ground
    # instanced while leaving the original live submissions in their order.
    added.sort(key=lambda item: item.mesh)
    return added, dict(matched_live_cells=len(live_cells), matched_live_sections=matched,
                       saved_cells=terrain_cells, saved_river_surfaces=river_tiles, added_instances=len(added))


def main():
    from argparse import ArgumentParser
    from hashlib import file_digest
    import json
    from pathlib import Path
    from struct import Struct, pack, pack_into

    from ..hud_capture.minimap_atlas import save_fingerprint
    from ..presentation_capture.exclusive_run import BONE, FRAME, FRAME_FLAGS, FRAME_PARAMETERS, STREAM, SURFACE_EMISSION_MOTION, read_motion_size
    from .live_assets import catalog_fingerprint, terrain_catalog

    parser = ArgumentParser(description=__doc__)
    for name in ('device-save', 'romfs', 'catalog', 'stream', 'output'):
        parser.add_argument(f'--{name}', type=Path, required=True)
    parser.add_argument('--frame', type=int, required=True)
    args = parser.parse_args()
    instance = Struct('<I16f')
    try:
        metadata = json.loads(args.catalog.with_suffix('.json').read_text(encoding='ascii'))
        with args.catalog.open('rb') as source:
            digest = file_digest(source, 'sha256').hexdigest()
        if metadata['asset_sha256'] != digest or metadata.get('minimap_fingerprint') != save_fingerprint(args.device_save):
            raise ValueError('expected the matching catalog and copied island save')
        catalog = terrain_catalog(args.romfs, river_bed=metadata.get('river_bed', False),
                                  field_grass=bool(metadata.get('field_grass_meshes')),
                                  waterfalls=bool(metadata.get('waterfall_meshes')))
        if catalog_fingerprint(catalog) != metadata['terrain_fingerprint']:
            raise ValueError('local terrain assets differ from the frame catalog')
        with args.stream.open('rb') as source:
            def read(size):
                data = source.read(size)
                if len(data) != size:
                    raise ValueError('truncated typed scene stream')
                return data

            magic, width, height, first, count, identity = STREAM.unpack(read(STREAM.size))
            if (magic != b'NXF1' or identity != digest.encode('ascii') or not 1 <= count <= 10000 or
                    not first <= args.frame < first + count):
                raise ValueError('expected a typed stream containing the selected frame and matching catalog')
            for expected in range(first, args.frame + 1):
                header = bytearray(read(FRAME.size))
                source_id, flags, size, bones, sprites = FRAME.unpack(header)
                if source_id != expected or flags & ~FRAME_FLAGS or size > 65536 or bones > 65536 or sprites > 4096:
                    raise ValueError('invalid typed scene frame')
                parameters = read(sum(length for bit, length in FRAME_PARAMETERS if flags & bit))
                if flags & SURFACE_EMISSION_MOTION:
                    motion_count = read(4)
                    parameters += motion_count + read(read_motion_size(int.from_bytes(motion_count, 'little')))
                offset_size = size * 4 if flags & 4 else 0
                foliage_size = size * 4 if flags & 8 else 0
                pose_and_ui_size = bones * BONE.size + sprites * 52
                if source_id != args.frame:
                    source.seek(size * instance.size + offset_size + pose_and_ui_size + foliage_size, 1)
                    continue
                placed = read(size * instance.size)
                offsets = read(offset_size)
                pose_and_ui = read(pose_and_ui_size)
                foliage = read(foliage_size)
        live = [Instance(row[0], row[1:5], row[5:]) for row in instance.iter_unpack(placed)]
        added, report = supplement_saved_field(args.device_save, args.romfs, catalog, live,
                                                albedo=metadata.get('terrain_albedo', False),
                                                river_mesh=metadata.get('river_mesh'))
        if size + len(added) > 65536:
            raise ValueError('the full field exceeds the typed instance limit')
        pack_into('<I', header, 12, size + len(added))
        with args.output.open('xb') as destination:
            destination.write(STREAM.pack(magic, width, height, args.frame, 1, identity))
            destination.write(header)
            destination.write(parameters)
            destination.write(placed)
            for item in added:
                destination.write(instance.pack(item.mesh, *item.rgba, *item.model))
            destination.write(offsets)
            if flags & 4:
                destination.write(b'\xff' * (4 * len(added)))
            destination.write(pose_and_ui)
            destination.write(foliage)
            if flags & 8:
                destination.write(pack('<f', -2.0) * len(added))
        print(json.dumps(report))
    except (OSError, ValueError, KeyError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
