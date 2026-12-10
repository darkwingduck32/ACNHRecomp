"""Compare producer-only live frames with independent selector-based renders."""
from argparse import ArgumentParser
from collections import Counter
from hashlib import sha256
import json
from math import isclose
from pathlib import Path
import re
import subprocess

from ..capture import Capture, read_capture
from ..snapshot import write_snapshot
from ..terrain_bypass.authored_config import wave_bytes
from .live_assets import terrain_catalog
from .verify_live import proven_terrain_identities, reconstruct_terrain, with_authored_drum


REJECTED = 'native scene live: producer-only frame '
PUBLISHED = re.compile(r'native scene live producers: frame (\d+) enrolled (\d+) catalog_nodes (\d+) '
                       r'instances (\d+) projection_sources (\d+) accept_calls 0')
PROJECTION_BITS = {0x3883AB0: 1, 0x37E567C: 2}


def published_reports(path):
    reports = {}
    for line in path.read_text(encoding='utf-8', errors='replace').splitlines():
        if line.startswith(REJECTED):
            raise ValueError(line)
        if not line.startswith('native scene live producers:'):
            continue
        match = PUBLISHED.fullmatch(line)
        if match is None:
            raise ValueError('producer-only frame included a selector callback or a malformed report')
        frame, enrolled, nodes, instances, projection = map(int, match.groups())
        if frame in reports or not 0 < enrolled or nodes > enrolled or instances < nodes or projection not in (1, 2, 3):
            raise ValueError(f'invalid producer publication report for frame {frame}')
        reports[frame] = enrolled, nodes, instances, projection
    return reports


def raw_producer_counts(capture, identities, catalog, aspect):
    sections = Counter((item.archive, item.model) for item in catalog)
    nodes = {}
    projection = 0
    for row in capture.rows:
        if row.kind == 7 and row.fields[5] == 0x386D430:
            break
        if row.kind == 1:
            nodes[row.fields[:2]] = tuple(identities.get(hex(row.fields[3]), {}).get('candidates', ()))
        if (row.kind == 4 and row.fields[2] in PROJECTION_BITS and row.floats(17, 1)[0] == 100000 and
                isclose(row.floats(22, 1)[0], aspect, rel_tol=1e-5)):
            projection |= PROJECTION_BITS[row.fields[2]]
    return len(nodes), sum(identity in sections for identity in nodes.values()), sum(
        sections[identity] for identity in nodes.values()), projection


def verify(producer_case, reference_case, romfs, renderer, *, drum=False):
    raw = reference_case / 'scene.raw'
    capture = read_capture(raw)
    expected = set(range(capture.frame - 1, capture.frame + 2))
    reports = published_reports(producer_case / 'stdout.log')
    if reports.keys() != expected:
        raise ValueError('producer-only and raw reference capture windows differ')
    catalog = terrain_catalog(romfs)
    identities = json.loads(raw.with_name(raw.name + '.identity.json').read_text(encoding='utf-8-sig'))
    identities = proven_terrain_identities(identities, catalog)
    wave = wave_bytes(romfs.parent) if drum else None
    folder = producer_case / f'check-{reference_case.name}'
    folder.mkdir(exist_ok=True)
    command = [str(renderer.resolve(strict=True))]
    counts = {}
    for frame in sorted(expected):
        source = Capture(frame, tuple(row for row in capture.rows if row.frame == frame))
        if wave is not None:
            source = with_authored_drum(source, wave)
        scene, report = reconstruct_terrain(source, identities, catalog, romfs, drum=drum)
        raw_counts = raw_producer_counts(source, identities, catalog, scene.width / scene.height)
        if raw_counts[:3] != reports[frame][:3] or not raw_counts[3]:
            raise ValueError(f'raw and live producer counts differ for frame {frame}')
        counts[frame] = report['instances'], raw_counts[3]
        snapshot, image = folder / f'{frame}.nxs', folder / f'{frame}.ppm'
        write_snapshot(snapshot, scene)
        command.extend((str(snapshot), str(image)))
    subprocess.run(command, check=True)
    for frame in sorted(expected):
        image = (producer_case / 'native' / f'frame_{frame:020d}.ppm').read_bytes()
        if image != (folder / f'{frame}.ppm').read_bytes():
            raise ValueError(f'producer-only frame {frame} differs from independent selector-based rendering')
        accepted, raw_projection = counts[frame]
        enrolled, nodes, emitted, live_projection = reports[frame]
        print(f'{frame}\t{enrolled}\t{nodes}\t{emitted}\t{accepted}\t{live_projection}\t{raw_projection}\t'
              f'{sha256(image).hexdigest()}')


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('producer_case', type=Path)
    parser.add_argument('reference_case', type=Path)
    parser.add_argument('romfs', type=Path)
    parser.add_argument('renderer', type=Path)
    parser.add_argument('--drum', action='store_true', help='Reconstruct the authored field deformation')
    args = parser.parse_args()
    verify(args.producer_case, args.reference_case, args.romfs, args.renderer, drum=args.drum)


if __name__ == '__main__':
    main()
