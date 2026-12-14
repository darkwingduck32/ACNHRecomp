"""Validate a stock bloom mask witness and report the inputs for a native comparison."""
from argparse import ArgumentParser
from collections import defaultdict
import json
from math import isfinite
from pathlib import Path
from struct import pack

from .bloom_mask import BloomMask


def witness(lines, expected=None):
    events = defaultdict(lambda: defaultdict(list))
    for line in lines:
        if line.startswith('bloom-mask '):
            _, kind, frame, *words = line.split()
            frame = int(frame)
            if expected is None or frame in expected:
                events[frame][kind].append(words)

    if not events or (expected is not None and set(events) != set(expected)):
        raise ValueError('The bloom-mask observation window is absent or incomplete')

    frames = []
    for frame, rows in sorted(events.items()):
        if len(rows['draw']) != 1:
            raise ValueError(f'Expected one bloom-mask draw at frame {frame}')
        recorded, site, buffer, indices, replay_mark, level0, layer0, level1, layer1, fmt0, fmt1 = rows['draw'][0]
        if (recorded != str(frame - 1) or site != '392fa30' or not all(int(x, 16) for x in (buffer, indices)) or
                (level0, layer0, level1, layer1) != ('0',) * 4):
            raise ValueError(f'Unexpected or ambiguous bloom-mask draw at frame {frame}')

        targets = {}
        for role, texture, image, gpu, size, pool, fmt, width, height, levels, serial in rows['texture']:
            role, width, height, levels, serial = map(int, (role, width, height, levels, serial))
            if role in targets or role not in (0, 1, 2) or (width, height) != ((640, 360) if role == 2 else (320, 180)):
                raise ValueError(f'Unexpected bloom-mask texture at frame {frame}')
            base, length, pool_base = (int(x, 16) for x in (gpu, size, pool))
            if not all((base, length, pool_base, int(texture, 16), int(image, 16), levels)) or base < pool_base:
                raise ValueError(f'Missing bloom-mask storage at frame {frame}')
            targets[role] = dict(texture=texture, image=image, base=base, size=length, pool=pool_base, format=fmt,
                                 extent=(width, height), levels=levels, pass_serial=serial)
        if len(targets) != 3 or len({target['image'] for target in targets.values()}) != 3:
            raise ValueError(f'Bloom-mask texture roles are missing or aliased at frame {frame}')
        spans = sorted((target['base'], target['size']) for target in targets.values())
        if any(base + size > following for (base, size), (following, _) in zip(spans, spans[1:])):
            raise ValueError(f'Bloom-mask storage overlaps at frame {frame}')
        begins = [row for row in rows['begin'] if row[:2] == [targets[i]['texture'] for i in (0, 1)]]
        if len(begins) != 1 or not all(int(x, 16) for x in begins[0][2:4]):
            raise ValueError(f'Missing exact bloom-mask attachment views at frame {frame}')

        raster, = rows['raster']
        viewport = [float(x) for x in (*raster[:4], *raster[14:16])]
        scissor = [int(x) for x in raster[4:8]]
        if not all(map(isfinite, viewport)) or not all((viewport[2], viewport[3], *scissor[2:])):
            raise ValueError(f'Invalid bloom-mask raster area at frame {frame}')
        if (len(rows['polygon']) != 1 or len(rows['sampler']) != 1 or len(rows['blend-color']) != 1 or
                sorted([row[0] for row in rows['blend']]) != ['0', '1']):
            raise ValueError(f'Missing bloom-mask raster or sampler state at frame {frame}')

        geometry, = rows['indices']
        if len(geometry) != 4 or sorted(row[0] for row in rows['attribute']) != ['0', '1']:
            raise ValueError(f'Missing bloom-mask vertex layout at frame {frame}')
        if sorted(tuple(row[:2]) for row in rows['vertex']) != [(i, j) for i in ('0', '1') for j in ('0', '1', '2')]:
            raise ValueError(f'Missing exact bloom-mask vertex attributes at frame {frame}')
        uniform, = rows['uniform']
        bloom = BloomMask.read(pack('<8I', *(int(word, 16) for word in uniform)))
        if len(rows['qualify']) > 1 or len(rows['splice']) > 1 or len(rows['sentinel']) > 1:
            raise ValueError(f'Multiple bloom splice decisions at frame {frame}')
        frames.append(dict(frame=frame, recorded_frame=int(recorded), site=site, command_buffer=buffer,
                           indices_address=indices,
                           replay_mark=int(replay_mark), attachment_formats=(fmt0, fmt1),
                           textures=[targets[i] for i in range(3)], attachment_ops=begins[0][2:],
                           viewport=viewport, scissor=scissor, color_state=raster[8:14], alpha_ref=float(raster[16]),
                           horizontal_scale=float(raster[17]), polygon=rows['polygon'][0], blend=rows['blend'],
                           blend_color=rows['blend-color'][0], sampler=rows['sampler'][0],
                           geometry=dict(indices=geometry, attributes=rows['attribute'], vertices=rows['vertex']),
                           uniform_words=uniform, luminance_alpha=bloom.luminance_alpha,
                           cap_unused_gain_limit=bloom.cap_unused_gain_limit,
                           qualify=rows['qualify'][0][0] if rows['qualify'] else None,
                           splice=[int(x) for x in rows['splice'][0]] if rows['splice'] else None,
                           sentinel=bool(rows['sentinel'])))
    return dict(frames=frames)


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('trace', type=Path)
    parser.add_argument('--first', type=int)
    parser.add_argument('--last', type=int)
    args = parser.parse_args()
    expected = None
    if args.first is not None or args.last is not None:
        if args.first is None or args.last is None or not 2 <= args.first <= args.last < args.first + 16:
            parser.error('Use a positive witness window of up to 16 frames')
        expected = range(args.first, args.last + 1)
    try:
        with args.trace.open(encoding='utf-8', errors='replace') as lines:
            print(json.dumps(witness(lines, expected), indent=2))
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
