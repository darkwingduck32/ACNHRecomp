"""Find the stock window-copy pass and its observed aliases in a feedback trace."""
from argparse import ArgumentParser
from collections import defaultdict
import json
from pathlib import Path


BLIT_FRAGMENT = 0x926C63B0B9B0A7B6


def feedback_rows(lines):
    events = defaultdict(list)
    for line in lines:
        if not line.startswith('native-feedback '):
            continue
        _, event, frame, time, site, *words = line.split()
        events[event].append((int(frame), int(time), site, *map(lambda word: int(word, 16), words)))
    return events


def report(lines):
    events = feedback_rows(lines)

    transfers = ('texture_copy_record', 'texture_copy_queued', 'jpeg_handoff', 'album_texture', 'album_cpu_pixels')
    if any(events[kind] for kind in ('graphics_read_limit', *transfers)):
        raise ValueError('Trace contains a consumer or an incomplete graphics observation')

    storage = defaultdict(set)
    for frame, _, _, obj, image, base, size, pool, _ in events['texture_storage']:
        storage[obj, image].add((base, size, pool))
    by_frame = []
    ring = {}
    sources = set()
    for frame, time, site, window, _, index, *_ in events['window_acquire']:
        target, = [row for row in events['render_target'] if row[0] == frame and row[1] > time
                   and row[5] == 0x25 and row[6:] == (0, 1600 << 32 | 900, 0)]
        _, _, _, obj, image, *_ = target
        source, = [row[5] for row in events['graphics_read'] if row[0] == frame and row[1] > target[1]
                   and row[3] == BLIT_FRAGMENT and row[6] == image]
        if any(row[5] == image for row in events['graphics_read']):
            raise ValueError(f'Window image {image:x} was sampled in graphics')
        if any(row[6] == image for row in events['compute_sample']):
            raise ValueError(f'Window image {image:x} was sampled in compute')
        ranges = storage[obj, image]
        if len(ranges) != 1:
            raise ValueError(f'Ambiguous storage for window image {image:x}')
        ((base, size, pool),) = ranges
        if not size or not pool or base < pool:
            raise ValueError(f'Invalid storage for window image {image:x}')
        overlaps = [(o, i) for (o, i), ranges in storage.items() if i != image and
                    any(base < b + s and b < base + size for b, s, _ in ranges)]
        if overlaps:
            raise ValueError(f'Window image {image:x} overlaps another observed image')
        entry = (obj, image, base, size, pool)
        if ring.setdefault((window, index), entry) != entry:
            raise ValueError(f'Window index {index} changed incarnation')
        sources.add(source)
        by_frame.append(dict(replay_frame=frame, acquisition_site=site, slot=index, guest_texture=hex(obj),
                             image=hex(image), source_image=hex(source), window_pool=hex(pool),
                             storage_offset=hex(base - pool), storage_bytes=hex(size)))
    if not by_frame:
        raise ValueError('No terminal draws found')
    return dict(acquired_frames=len(by_frame), distinct_window_slots=len(ring),
                observed_source_images=len(sources), frames=by_frame)


def witness(lines, expected=None):
    events = defaultdict(dict)
    for line in lines:
        if not line.startswith('terminal-witness '):
            continue
        _, kind, stamp, *values = line.split()
        frame = int(stamp)
        if kind not in ('acquire', 'counter', 'replay', 'queue', 'present-input') or kind in events[frame]:
            raise ValueError(f'Unexpected or duplicate terminal event {kind!r} at frame {frame}')
        events[frame][kind] = values
    if not events or (expected is not None and set(events) != set(expected)):
        raise ValueError('The terminal event window is absent or incomplete')

    entries = []
    incarnations = {}
    for frame, row in sorted(events.items()):
        if tuple(row) != ('acquire', 'counter', 'replay', 'queue', 'present-input'):
            raise ValueError(f'Incomplete or unordered terminal trace at frame {frame}')
        acquisition_site, window, slot, texture = row['acquire']
        queue_site, *queued = row['queue']
        recorded, origin, command_buffer, indices, target, image, source_gpu, source_image, mask, level, layer = row['replay']
        presented, target_gpu, present_image, layout = row['present-input']
        if (acquisition_site, origin, queue_site) != ('37b92cc', '384a400', '3b0ef4c'):
            raise ValueError(f'Unexpected terminal guest instruction at frame {frame}')
        if (int(recorded) != frame or (window, slot, texture) != tuple(queued) or
                command_buffer != row['counter'][0] or texture != target or target != presented or
                image != present_image or (mask, level, layer) != ('f', '0', '0') or not int(layout)):
            raise ValueError(f'Terminal texture or recorder changed at frame {frame}')
        if not all(int(value, 16) for value in (texture, image, indices, target_gpu, source_gpu, source_image)):
            raise ValueError(f'Missing terminal allocation at frame {frame}')
        slot_identity = (texture, target_gpu, image)
        if incarnations.setdefault((window, slot), slot_identity) != slot_identity:
            raise ValueError(f'Terminal texture incarnation changed at frame {frame}')
        entries.append(dict(frame=frame, slot=int(slot), window=window, guest_texture=texture, image=image,
                            guest_gpu=target_gpu, indices=indices, source_gpu=source_gpu, source_image=source_image))
    return dict(frames=entries, incarnations=len(incarnations))


def readiness(lines):
    lines = list(lines)
    stock = witness(lines)
    expected = {}
    presents = {}
    for line in lines:
        if line.startswith('terminal-readiness '):
            _, phase, replay, before, source, after, exact = line.split()
            replay, before, source, after, exact = map(int, (replay, before, source, after, exact))
            phases = expected.setdefault(replay, {})
            if phase in phases:
                raise ValueError(f'Duplicate readiness at {phase} for frame {replay}')
            good = replay > 1 and replay == before == after and source == replay - 1
            if int(good) != exact:
                raise ValueError(f'Inconsistent readiness at {phase} for frame {replay}')
            phases[phase] = good
        elif line.startswith('native scene presented frame '):
            _, _, _, _, source, _, present = line.split()
            source, present = int(source), int(present)
            if source in presents:
                raise ValueError(f'Duplicate presentation from source {source}')
            presents[source] = present
    replays = {entry['frame'] for entry in stock['frames']}
    if set(expected) != replays:
        raise ValueError('Readiness coverage differs from the stock trace')
    for row in stock['frames']:
        frame = row['frame']
        phases = expected[frame]
        if tuple(phases) != ('record', 'replay', 'present-input') or presents.get(frame - 1) != frame + 1:
            raise ValueError(f'Incomplete readiness or present evidence at frame {frame}')
        row.update(readiness=phases, presented_source=frame - 1, present=frame + 1)
    return stock


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('trace', type=Path)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--witness', action='store_true', help='Validate the issued draw and present witness')
    mode.add_argument('--readiness', action='store_true', help='Validate the composed native readiness witness')
    args = parser.parse_args()
    try:
        with args.trace.open(encoding='utf-8', errors='replace') as lines:
            analyze = readiness if args.readiness else witness if args.witness else report
            print(json.dumps(analyze(lines), indent=2))
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
