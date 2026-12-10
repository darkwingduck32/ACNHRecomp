"""Independently reconstruct and verify three live ground or opaque terrain images."""
from argparse import ArgumentParser
from csv import DictReader
from hashlib import sha256
import json
from pathlib import Path
import subprocess

from ..camera import OUTDOOR_BENT_VIEW_CALLER, vulkan_view_projection
from ..capture import Capture, read_capture
from ..normalize import normalize
from ..snapshot import DrumParameters, Instance, Scene, write_snapshot
from ..terrain_bypass.authored_config import derived_row, wave_bytes
from ..terrain_selection import camera_rows, projection_row, select_terrain, unique_camera_matrix
from .live_assets import LIVE_EXTENT, base_mesh, resident_sections, terrain_catalog


def with_authored_drum(capture, wave):
    return Capture(capture.frame, (*capture.rows, derived_row(capture, wave)))


def reconstruct(capture, identities, mesh, *, drum=False):
    width, height = LIVE_EXTENT
    view_caller = OUTDOOR_BENT_VIEW_CALLER if drum else 0x374B944
    view_index = unique_camera_matrix(capture, list(camera_rows(capture, 3, view_caller)), 48, 'live ground view')
    projection_index = projection_row(capture, 0x3883AB0, 100000, width / height)
    matrix = vulkan_view_projection(capture.rows[view_index].floats(0, 12),
                                    capture.rows[projection_index].floats(0, 16))
    queued = {}
    selected = {}
    instances = []
    for row in capture.rows:
        if row.frame != capture.frame:
            continue
        key = row.fields[:2]
        if row.kind == 1:
            queued[key] = row
        elif row.kind == 2 and row.word(31) and row.subtype == 0:
            source = queued[key]
            resource = source.fields[3]
            placement = (resource, source.words[:48])
            if key in selected:
                if selected[key] != placement:
                    raise ValueError(f'changed accepted terrain node in frame {capture.frame}')
                continue
            selected[key] = placement
            names = identities.get(hex(resource), {}).get('candidates', ())
            if {'FldUnit', 'Base_0'}.issubset(names):
                instances.append(Instance(0, (0.43, 0.64, 0.25, 1), source.floats(0, 12)))
    deformation = None
    if drum:
        row, = [row for row in capture.rows if row.kind == 50 and row.frame == capture.frame]
        deformation = DrumParameters(row.floats(0, 4), row.floats(4, 4))
    return Scene(width, height, matrix, [mesh], instances, drum=deformation)


def proven_terrain_identities(identities, catalog):
    pairs = {(section.archive, section.model) for section in catalog}
    archives = {archive for archive, _ in pairs}
    result = {}
    for resource, identity in identities.items():
        paths = identity.get('paths', {})
        archive_names = [name for name in paths if name in archives
                         and paths[name] == {'base': 'resource', 'offsets': [56, 72, 32]}]
        model_names = [name for name in paths if paths[name] == {'base': 'model', 'offsets': [8]}]
        if len(archive_names) == 1 and len(model_names) == 1 and (archive_names[0], model_names[0]) in pairs:
            result[resource] = {'candidates': [*archive_names, *model_names]}
    return result


def reconstruct_terrain(capture, identities, catalog, romfs, *, drum=False, river_bed=False):
    same_frame = Capture(capture.frame, tuple(row for row in capture.rows if row.frame == capture.frame))
    if [row.fields[5] for row in same_frame.rows if row.kind == 7] != [0x386D430]:
        raise ValueError('expected a single outdoor color pass in the raw terrain capture')
    caller = OUTDOOR_BENT_VIEW_CALLER if drum else 0x374B944
    selection = select_terrain(same_frame, identities, romfs, caller, 0x3883AB0, 100000, drum=drum,
                               river_bed=river_bed)
    return normalize(same_frame, selection, romfs, shared_assets=(section.asset for section in resident_sections(catalog)))


def verify(case, romfs, renderer, *, terrain=False, drum=False):
    raw = case / 'scene.raw'
    center = read_capture(raw).frame
    identities = json.loads((case / 'scene.raw.identity.json').read_text(encoding='utf-8-sig'))
    folder = case / 'native-check'
    folder.mkdir(exist_ok=True)
    if terrain:
        catalog = terrain_catalog(romfs)
        identities = proven_terrain_identities(identities, catalog)
        with (case / 'native/native_scene_live.tsv').open(encoding='utf-8', newline='') as stream:
            rows = list(DictReader(stream, delimiter='\t'))
        reports = {int(row['frame']): row for row in rows}
        if len(reports) != len(rows):
            raise ValueError('duplicate frames in the native terrain timing report')
    else:
        mesh = base_mesh(romfs)
    args = [str(renderer.resolve(strict=True))]
    expected_images = {}
    wave = wave_bytes(romfs.parent) if drum else None
    for frame in range(center - 1, center + 2):
        capture = read_capture(raw, frame=frame)
        if wave is not None:
            capture = with_authored_drum(capture, wave)
        if terrain:
            scene, report = reconstruct_terrain(capture, identities, catalog, romfs, drum=drum)
            (folder / f'{frame}.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
        else:
            scene = reconstruct(capture, identities, mesh, drum=drum)
        expected = folder / f'{frame}.ppm'
        if scene.instances:
            snapshot = folder / f'{frame}.nxs'
            write_snapshot(snapshot, scene)
            args.extend((str(snapshot), str(expected)))
        else:
            header = f'P6\n{scene.width} {scene.height}\n255\n'.encode('ascii')
            expected.write_bytes(header + bytes(scene.width * scene.height * 3))
        expected_images[frame] = (expected, len(scene.meshes), len({instance.mesh for instance in scene.instances}),
                                  len(scene.instances))
    if len(args) > 1:
        subprocess.run(args, check=True)
    for frame, (expected, meshes, used, count) in expected_images.items():
        actual = (case / 'native' / f'frame_{frame:020d}.ppm').read_bytes()
        if actual != expected.read_bytes():
            raise ValueError(f'live frame {frame} differs from its independently reconstructed scene')
        if terrain:
            report = reports.get(frame)
            if report is None or (int(report['meshes']), int(report['instances'])) != (meshes, count):
                raise ValueError(f'live frame {frame} has wrong mesh or instance counts')
            print(f'{frame}\t{meshes}\t{used}\t{count}\t{sha256(actual).hexdigest()}')
        else:
            print(f'{frame}\t{count}\t{sha256(actual).hexdigest()}')


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('case', type=Path)
    parser.add_argument('romfs', type=Path)
    parser.add_argument('renderer', type=Path)
    parser.add_argument('--terrain', action='store_true', help='Verify the full opaque terrain catalog')
    parser.add_argument('--drum', action='store_true', help='Verify the independently authored outdoor deformation')
    args = parser.parse_args()
    verify(args.case, args.romfs, args.renderer, terrain=args.terrain, drum=args.drum)


if __name__ == '__main__':
    main()
