"""Identify exact four-vertex caster streams outside the first Base_0 proof."""
from argparse import ArgumentParser
from collections import Counter, defaultdict
import json
from pathlib import Path

from ..capture import read_capture
from ..reference_capture.live_assets import terrain_catalog
from .witness import matches_geometry, one, selector_nine_sources, shadow_rows


def classify(capture, source_frame, identities, catalog):
    replay_frame = source_frame + 1
    placements = defaultdict(set)
    for producer, accepted in selector_nine_sources(capture, source_frame):
        if not accepted.word(6) & 0x80 or accepted.words[44] != 1:
            continue
        labels = identities.get(hex(producer.fields[3]), {}).get('paths', {})
        archives = [name for name, path in labels.items() if path == {'base': 'resource', 'offsets': [56, 72, 32]}]
        models = [name for name, path in labels.items() if path == {'base': 'model', 'offsets': [8]}]
        if len(archives) == len(models) == 1:
            placements[producer.words[:48]].add((archives[0], models[0]))
    geometry = shadow_rows(capture, replay_frame, 9)
    streams = {r.fields[1]: r for r in geometry}
    if len(streams) != len(geometry):
        raise ValueError('ambiguous vertex streams for one shadow index address')
    shapes = {index: [part for part in catalog if matches_geometry(row, part.mesh)] for index, row in streams.items()}
    draws = Counter()
    unknown = 0
    for row in shadow_rows(capture, replay_frame, 7):
        labels = placements.get(row.words[:48], ())
        candidates = [part for part in shapes.get(row.fields[4], ()) if (part.archive, part.model) in labels]
        if len(candidates) != 1:
            unknown += 1
            continue
        part, = candidates
        draws[part.archive, part.model, part.shape, part.material] += 1
    stats = one(shadow_rows(capture, replay_frame, 8), 'shadow pass completion')
    if stats.fields[-1] != stats.fields[3] or sum(draws.values()) + unknown != stats.fields[-1]:
        raise ValueError('incomplete physical shadow draw count')
    return dict(source_frame=source_frame, replay_frame=replay_frame, full_pass_draws=stats.fields[1],
                six_index_draws=stats.fields[3], unmatched_six_index_draws=unknown,
                matched_opaque_groups=[dict(archive=key[0], model=key[1], shape=key[2], material=key[3], draws=count)
                                       for key, count in sorted(draws.items())])


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path)
    parser.add_argument('--romfs', required=True, type=Path)
    args = parser.parse_args()
    try:
        capture = read_capture(args.capture)
        identities = json.loads(Path(f'{args.capture}.identity.json').read_text(encoding='utf-8-sig'))
        catalog = terrain_catalog(args.romfs, river_bed=True)
        frames = [classify(capture, frame, identities, catalog) for frame in (capture.frame - 1, capture.frame)]
        print(json.dumps({'frames': frames}, indent=2))
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
