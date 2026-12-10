"""Select the measured opaque terrain from a private ACNH 3.0.3 capture."""
from argparse import ArgumentParser
from collections import Counter
import json
from math import isclose
from pathlib import Path

from .bfres_geometry import model_sections
from .camera import OUTDOOR_BENT_VIEW_CALLER
from .capture import read_capture


TERRAIN_ARCHIVES = {'FldUnit', 'FldUnitCliff', 'FldUnitRiver'}
OPAQUE_TERRAIN = {'mGrass': (0.43, 0.64, 0.25, 1), 'mCliff': (0.67, 0.44, 0.26, 1)}
RIVER_BED_COLOR = (0.65, 0.54, 0.33, 1)


def terrain_color(archive, material, *, river_bed=False):
    if river_bed and archive == 'FldUnitRiver' and material == 'mRiver':
        return RIVER_BED_COLOR
    return OPAQUE_TERRAIN.get(material)


def camera_rows(capture, kind, caller):
    return (index for index, row in enumerate(capture.rows)
            if row.kind == kind and row.frame == capture.frame and row.fields[2] == caller)


def unique_camera_matrix(capture, indexes, size, description):
    if not indexes:
        raise ValueError(f'{description} was absent for frame {capture.frame}')
    if len({capture.rows[index].words[:size] for index in indexes}) != 1:
        raise ValueError(f'{description} produced different matrices within one frame')
    return indexes[0]


def projection_row(capture, caller, far, aspect):
    callers = (caller, 0x37E567C) if caller == 0x3883AB0 else (caller,)
    indexes = []
    for source in callers:
        for index in camera_rows(capture, 4, source):
            _, clip_far, _, _, _, _, source_aspect = capture.rows[index].floats(16, 7)
            if isclose(clip_far, far, rel_tol=1e-5) and isclose(source_aspect, aspect, rel_tol=1e-5):
                indexes.append(index)
    return unique_camera_matrix(capture, sorted(indexes), 64, f'field projection at {caller:#x}')


def drum_row(capture):
    indexes = [index for index, row in enumerate(capture.rows)
               if row.frame == capture.frame and row.kind == 50 and row.subtype in (0, 1)]
    return unique_camera_matrix(capture, indexes, 32, 'authored Drum parameters')


def select_terrain(capture, identities, game_root, view_caller, projection_caller, projection_far, *,
                   drum=False, river_bed=False):
    if drum and view_caller != OUTDOOR_BENT_VIEW_CALLER:
        raise ValueError('Drum parameters require the bent outdoor view')
    # The pass has several selectors for a node. The world-space opaque mesh is shared across them.
    latest = {}
    accepted = {}
    changed = set()
    accepted_observations = 0
    for index, row in enumerate(capture.rows):
        key = row.fields[:2]
        if row.kind == 1:
            latest[key] = index
        elif row.kind == 2 and row.frame == capture.frame and row.word(31):
            accepted_observations += 1
            if key not in latest:
                raise ValueError('accepted terrain node had no captured producer')
            enqueue = latest[key]
            source = capture.rows[enqueue]
            if key not in accepted:
                accepted[key] = (enqueue, index)
            else:
                previous = capture.rows[accepted[key][0]]
                if previous.fields[3] != source.fields[3] or previous.words[:48] != source.words[:48]:
                    changed.add(key)

    extents = {row.fields[2:4] for row in capture.rows if row.kind == 7 and row.frame == capture.frame}
    if len(extents) != 1:
        raise ValueError(f'expected one terrain pass extent for frame {capture.frame}, found {sorted(extents)}')
    extent, = extents
    width, height = extent
    if not width or not height:
        raise ValueError(f'invalid terrain pass extent {extent}')
    view = unique_camera_matrix(capture, list(camera_rows(capture, 3, view_caller)), 48,
                                f'field view at {view_caller:#x}')
    projection = projection_row(capture, projection_caller, projection_far, width / height)
    omissions = Counter()
    items = []
    sections_by_model = {}
    for key, (enqueue, selector) in accepted.items():
        if key in changed:
            omissions['multiple placements for one accepted terrain node'] += 1
            continue
        resource = hex(capture.rows[enqueue].fields[3])
        candidates = set(identities.get(resource, {}).get('candidates', ()))
        archives = candidates & TERRAIN_ARCHIVES
        if len(archives) != 1 or len(candidates) != 2:
            category = next((name for name in ('FldProcGrass', 'FldUnitFall') if name in candidates), None)
            omissions[category or 'unresolved terrain resource'] += 1
            continue
        archive, = archives
        model, = candidates - archives
        asset_path = f'Model/{archive}.Nin_NX_NVN.zs'
        member = 'output.bfres'
        if (archive, model) not in sections_by_model:
            sections_by_model[archive, model] = model_sections(game_root / asset_path, member, model)
        for section in sections_by_model[archive, model]:
            color = terrain_color(archive, section.material, river_bed=river_bed)
            if color is None or section.mesh_count != 1:
                omissions[f'{archive} / {section.material} section'] += 1
                continue
            items.append(dict(enqueue=enqueue, accepted=selector, color=color,
                              evidence='archive and model names from the captured resource, matched to local BFRES',
                              asset=dict(archive=asset_path, member=member, model=model, shape=section.name, mesh=0)))

    manifest = dict(frame=capture.frame, extent=extent, view=view, projection=projection, accepted_nodes=len(accepted),
                    accepted_observations=accepted_observations, items=items,
                    omissions=[dict(category=category, count=count) for category, count in sorted(omissions.items())])
    if drum:
        manifest['drum'] = drum_row(capture)
    return manifest


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path)
    parser.add_argument('identities', type=Path)
    parser.add_argument('game_root', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--frame', type=int)
    parser.add_argument('--view-caller', type=lambda value: int(value, 0))
    parser.add_argument('--projection-caller', type=lambda value: int(value, 0), required=True)
    parser.add_argument('--projection-far', type=float, required=True)
    parser.add_argument('--drum', action='store_true', help='Use authored terrain deformation and its camera')
    parser.add_argument('--river-bed', action='store_true', help='Include the authored opaque riverbed sections')
    args = parser.parse_args()
    capture = read_capture(args.capture, frame=args.frame)
    identities = json.loads(args.identities.read_text(encoding='utf-8-sig'))
    view_caller = (args.view_caller if args.view_caller is not None else
                   (OUTDOOR_BENT_VIEW_CALLER if args.drum else 0x374b944))
    manifest = select_terrain(capture, identities, args.game_root, view_caller, args.projection_caller,
                              args.projection_far, drum=args.drum, river_bed=args.river_bed)
    args.output.write_text(json.dumps(manifest, indent=2) + '\n', encoding='utf-8')


if __name__ == '__main__':
    main()
