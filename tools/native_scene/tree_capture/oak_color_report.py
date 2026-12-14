"""Compare the pre-encoding oak source to the geometry-qualified stock draw capture."""
from argparse import ArgumentParser
from collections import defaultdict
from dataclasses import replace
import json
from pathlib import Path
from struct import pack, unpack

from ..capture import read_capture
from .selection import select_foreground, tree_labels


def word(value):
    return unpack('<I', pack('<f', value))[0]


def matrix_key(values):
    # Numeric transform equality treats both IEEE zero encodings identically.
    return tuple(0 if value == 0 else value for value in values)


def compare(capture, lines, labels):
    rows = defaultdict(dict)
    for line in lines:
        if not line.startswith('oak-color '):
            continue
        _, kind, frame, *data = line.split()
        if kind.startswith('missing-') or kind == 'frame-limit':
            raise ValueError(f'incomplete stock witness at frame {frame}')
        if kind in ('draw', 'params', 'world'):
            draw, *payload = data
            row = rows[int(frame), int(draw)]
            if kind in row:
                raise ValueError(f'duplicate stock witness at draw {draw}')
            row[kind] = payload
    stock = defaultdict(dict)
    expected_frames = range(capture.frame - 1, capture.frame + 2)
    for (frame, draw), row in rows.items():
        if frame not in expected_frames or set(row) != {'draw', 'params', 'world'}:
            raise ValueError(f'invalid stock witness at draw {draw}')
        section = row['draw'][0]
        if section not in ('trunk', 'camera-front'):
            raise ValueError(f'unexpected camera archive section {section}')
        affine = matrix_key(unpack('<12f', pack('<12I', *[int(x, 16) for x in row['world']])))
        pair = stock[frame].setdefault(affine, {})
        if section in pair:
            raise ValueError(f'duplicate {section} draw at frame {frame}')
        pair[section] = int(row['params'][2], 16)
    reports = []
    for frame in expected_frames:
        drawn = stock[frame]
        if not drawn or any(set(pair) != {'trunk', 'camera-front'} or pair['trunk'] != pair['camera-front']
                            for pair in drawn.values()):
            raise ValueError(f'incomplete trunk and canopy color joins at frame {frame}')
        trees = [tree for tree in select_foreground(replace(capture, frame=frame), labels)
                 if tree.name == 'PltTreeOak4' and tree.foliage_row is not None]
        joined = [(tree, drawn[matrix_key(tree.world)]['trunk']) for tree in trees
                  if matrix_key(tree.world) in drawn]
        if not joined or any(word(tree.foliage_row) != value for tree, value in joined):
            raise ValueError(f'oak palette witness differs from the registered source at frame {frame}')
        reports.append(dict(frame=frame, registered=len(trees), stock_pairs=len(drawn), joined=len(joined),
                            distinct_stock_rows=len({pair['trunk'] for pair in drawn.values()})))
    return reports


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('run', type=Path)
    parser.add_argument('--romfs', type=Path, default=Path('private/game/romfs'))
    args = parser.parse_args()
    try:
        capture = read_capture(args.run / 'scene.raw')
        with (args.run / 'stdout.log').open(encoding='utf-8', errors='replace') as lines:
            print(json.dumps(compare(capture, lines, tree_labels(args.romfs)), indent=2))
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
