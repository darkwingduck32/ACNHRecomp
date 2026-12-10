"""Verify neutral mGrass material coverage for the pinned standard-field catalog."""

from argparse import ArgumentParser
from collections import Counter
from dataclasses import replace
from hashlib import sha256
import json
from pathlib import Path
from struct import pack

from ..bfres_geometry import GeometryError, _Bfres, _resource_member
from ..capture import read_capture
from ..reference_capture.live_assets import archive_path
from .ground import MODEL, SHAPE, load_ground_asset, material_evidence


BASE = ('FldUnit', MODEL, SHAPE)
ADDITIONAL = frozenset((('FldUnitCliff', 'Cliff3B_0', 'GrassB__mGrass'),
                        ('FldUnitCliff', 'Cliff3B_0', 'GrassT__mGrass'),
                        ('FldUnitCliff', 'Cliff5B_0', 'GrassB__mGrass'),
                        ('FldUnitCliff', 'Cliff5B_0', 'GrassT__mGrass'),
                        ('FldUnitCliff', 'Cliff7A_0', 'GrassB__mGrass'),
                        ('FldUnitCliff', 'Cliff7A_0', 'GrassT__mGrass'),
                        ('FldUnitRiver', 'River2A_0', 'GrassA__mGrass'),
                        ('FldUnitRiver', 'River4A_0', 'GrassA__mGrass'),
                        ('FldUnitRiver', 'River4B_0', 'GrassA__mGrass'),
                        ('FldUnitRiver', 'River5B_0', 'GrassA__mGrass')))
CERTIFIED = ADDITIONAL | {BASE}
BFRES_SHA256 = {
    'FldUnit': '787ba5ae497b3fb050224adff5a8f4e69c8f532c43e0665b55732aa5c997da69',
    'FldUnitCliff': 'dfa50d6270133b1252fe532e333a4b5f615f34f2e404853fac72cf76c35591c8',
    'FldUnitRiver': '3c2aaea625e15c8f02b1938ab8efa4db741e2717c48f2d56b29232133c6cc0a1',
}
ATLAS_RGBA_SHA256 = {
    'mGrass_Mix': 'cc2081f4254d0ce93649bd786632a9ca2fe89da2a36ec791b2ebbb44b9023b97',
    'mGrass_Grd': '82ffa40e5fdefb068a7441271900d52801101c04b3a6fced4a999facaf41f82d',
}


def verified_atlases(romfs, untiler, expected_meshes):
    """Read the pinned standard-field assets and match each selected neutral material."""
    assets = {}
    for archive in sorted({BASE[0], *(key[0] for key in expected_meshes)}):
        data = _resource_member(romfs / archive_path(archive), 'output.bfres')
        if sha256(data).hexdigest() != BFRES_SHA256[archive]:
            raise GeometryError(f'{archive} BFRES differs from the certified mGrass material source')
        if archive != BASE[0] and b'BNTX\0\0\0\0' in data:
            raise GeometryError(f'{archive} contains an unexpected local atlas provider')
        assets[archive] = _Bfres(data)

    textures, base = load_ground_asset(assets[BASE[0]], untiler, expected_mesh=expected_meshes.get(BASE))
    if {name: sha256(texture.rgba).hexdigest() for name, texture in textures.items()} != ATLAS_RGBA_SHA256:
        raise GeometryError('decoded atlas bytes differ from the certified FldUnit provider')

    def lookup_signature(evidence):
        return (evidence['shader'], evidence['samplers'], evidence['aliases'], evidence['sampler_states'],
                tuple(pack('<6f', *evidence['texture_srt'][f'tex_srt{index}']) for index in range(3)))

    signature = lookup_signature(base)
    materials = {BASE: base}
    for identity, expected in expected_meshes.items():
        if identity == BASE:
            continue
        archive, model, shape = identity
        evidence = material_evidence(assets[archive], model_name=model, shape_name=shape, expected_mesh=expected)
        if lookup_signature(evidence) != signature:
            raise GeometryError(f'{archive}/{model}/{shape} differs from the Base_0 mGrass lookup')
        materials[identity] = evidence
    return textures, materials


def coverage_report(romfs, untiler, witness, base_stock, typed_capture):
    """Join authored evidence with the existing stock shape and typed scene observations."""
    from .assets import GRASS_AUTHOR_SITES, is_grass_row, select_grass_parameters

    _, materials = verified_atlases(romfs, untiler, dict.fromkeys(CERTIFIED))
    capture = read_capture(typed_capture)
    typed_rows = [row for row in capture.rows if is_grass_row(row)]
    frames = []
    for frame in witness['frames']:
        counts = Counter()
        for row in frame['shapes']:
            if not row['in_live_catalog']:
                continue
            key = row['archive'], row['model'], row['shape']
            if (key not in ADDITIONAL or row['material'] != 'mGrass' or row['mesh'] != 0 or
                    row['pre_encoding_status'] != 'verified' or row['calls'] <= 0):
                raise ValueError(f'unexpected witnessed grass section {key}')
            counts[key] += row['calls']
        if counts.keys() != ADDITIONAL or sum(counts.values()) != frame['catalog_leaves_with_live_witness']:
            raise ValueError('color-shape witness has incomplete mGrass coverage')
        source = frame['source_frame']
        params = select_grass_parameters(replace(capture, frame=source))
        entry, = [row for row in typed_rows if row.frame == source and row.subtype == 0]
        projection, = [row for row in typed_rows if row.frame == source and row.subtype == 3 and
                       row.fields[1] == GRASS_AUTHOR_SITES[3]]
        if entry.fields[0] != projection.fields[0] or entry.words[4:36] != projection.words[4:36]:
            raise ValueError('source projection differs between the author and outdoor pass')
        if (pack('<9f', *params.project_u, *params.project_v, params.season) !=
                pack('<9f', *base_stock['stock_projected_rows'][0], *base_stock['stock_projected_rows'][1],
                     base_stock['stock_calendar_coordinate'])):
            raise ValueError('walking typed scene projection or season differs from the Base_0 stock comparison')
        frames.append(dict(source_frame=frame['source_frame'], replay_frame=frame['replay_frame'],
                           project_u=params.project_u, project_v=params.project_v, season=params.season,
                           typed_scene=hex(entry.fields[0]), typed_projection_matches_author=True,
                           calls={'/'.join(identity): count for identity, count in sorted(counts.items())}))

    if (len(frames) != 3 or len({frame['source_frame'] for frame in frames}) != 3 or
            not base_stock['calendar_matches'] or base_stock['stock_projection_scene_row_matches'] != [[0], [1]] or
            base_stock['asset_material_srt_matches'] != [True] * 4):
        raise ValueError('missing pinned three-frame or Base_0 stock comparison')
    base = materials[BASE]
    shapes = []
    for identity, evidence in sorted(materials.items()):
        options = evidence['options']
        differences = {name: [base['options'].get(name), options.get(name)]
                       for name in sorted(base['options'].keys() | options.keys())
                       if base['options'].get(name) != options.get(name)}
        shapes.append(dict(archive=identity[0], model=identity[1], shape=identity[2], mesh=0,
                           options_differ_from_base=differences))
    return dict(
        scope='standard outdoor neutral mGrass lookup on the pinned island walking fixture',
        bfres_sha256=BFRES_SHA256, atlas_rgba_sha256=ATLAS_RGBA_SHA256,
        atlas_tiled_sha256=base['tiled_texture_sha256'], atlas_asset='FldUnit/output.bfres',
        stock_program_hashes=['c0aa42f5f330ef6d', '20bd0cfd20c2db06'],
        stock_program_evidence='selector-0 shape join on color and depth targets for all listed calls',
        stock_material_rows_comparison='Base_0 only',
        stock_atlas_descriptor_observations=0,
        sampler_aliases=base['aliases'], sampler_states=base['sampler_states'], texture_srt=base['texture_srt'],
        field_texture_providers={'regular': 'FldUnit', 'conditional_wherearen': [
            'FldUnitWherearen', 'FldUnitWherearenGardenSand']},
        source_sites={'base_archive': '0x14636dc', 'cliff_archive': '0x146377c', 'river_archive': '0x146381c',
                      'ordinary_atlas_list': '0x1463c94', 'conditional_wherearen_list': '0x1463cb4',
                      'lookup_callers': ['0x1463ed0', '0x14640fc'], 'texture_container_lookup': '0x37fe410',
                      'projection_rows': ['0x146937c', '0x1469388']},
        shapes=shapes, frames=frames,
    )


def main():
    parser = ArgumentParser(description=__doc__)
    for name in ('romfs', 'untiler', 'shape_witness', 'base_stock', 'typed_capture', 'output'):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    report = coverage_report(args.romfs, args.untiler, json.loads(args.shape_witness.read_text(encoding='utf-8-sig')),
                             json.loads(args.base_stock.read_text(encoding='utf-8-sig')), args.typed_capture)
    args.output.write_text(json.dumps(report, indent=2, allow_nan=False) + '\n', encoding='utf-8')


if __name__ == '__main__':
    main()
