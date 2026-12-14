"""Separate observed CPU reads, readback handoffs, and synchronization intent."""
import argparse
from collections import Counter, defaultdict
import json
from pathlib import Path
from typing import NamedTuple


class Event(NamedTuple):
    kind: str
    frame: int
    ns: int
    caller: str
    a: int
    b: int
    c: int
    d: int
    e: int
    f: int


INTENT = {
    "buffer_invalidate", "buffer_map", "fence", "pool_finalize", "pool_invalidate",
    "pool_map", "queue_finish", "sync_wait", "window_acquire",
}


def read_events(lines):
    for line in lines:
        _, marker, row = line.partition("native-feedback ")
        if marker:
            kind, frame, ns, caller, *data = row.split()
            yield Event(kind, int(frame), int(ns), caller, *(int(value, 16) for value in data))


def compute_sample_aliases(events):
    targets = defaultdict(dict)
    storage = defaultdict(set)
    for event in events:
        if event.kind == 'render_target':
            targets[event.frame].setdefault(event.b, set()).add((event.d, event.c, event.e, event.f))
        elif event.kind == 'texture_storage' and event.c and event.d and event.e:
            storage[event.frame, event.b].add((event.e, event.c, event.c + event.d))
    result = []
    for event in events:
        if event.kind != 'compute_sample':
            continue
        attached = targets[event.frame]
        extent = storage[event.frame, event.d]
        overlapping = [image for image in attached if image != event.d and
                       any(pool == other and start < hi and lo < end
                           for pool, start, end in extent
                           for other, lo, hi in storage[event.frame, image])]
        result.append(dict(
            frame=event.frame, shader=f'{event.a:016x}', binding=event.b, texture=f'{event.c:x}',
            image=f'{event.d:x}', format=event.e, depth_comparison=bool(event.f),
            attached_images=[f'{event.d:x}'] if event.d in attached else [],
            attachment_views=[
                dict(depth=bool(depth), format=format_id, width=size >> 32, height=size & 0xffffffff,
                     level=subresource >> 32, layer=subresource & 0xffffffff)
                for depth, format_id, size, subresource in sorted(attached.get(event.d, ()))
            ],
            overlapping_storage_images=[f'{image:x}' for image in sorted(overlapping)],
        ))
    return result


def graphics_reads(events, *, include_time=False):
    targets = defaultdict(dict)
    stages = {1: 'vertex', 2: 'fragment'}
    mask32 = (1 << 32) - 1

    def inside(index, span):
        first, count = span >> 32, span & mask32
        return index >= first and (count == 0 or index < first + count)

    def describe(rows):
        return [dict(texture=f'{row.a:x}', depth=bool(row.d), format=row.c,
                     width=row.e >> 32, height=row.e & mask32, level=row.f >> 32, layer=row.f & mask32)
                for row in sorted(rows, key=lambda row: row.f)]

    edges = []
    for row in events:
        if row.kind == 'render_target':
            targets[row.frame, row.b][row.f] = row
        elif row.kind == 'graphics_read':
            source = targets[row.frame, row.c]
            destination = targets[row.frame, row.d]
            matching = [entry for subresource, entry in source.items()
                        if inside(subresource >> 32, row.e) and inside(subresource & mask32, row.f)]
            edge = dict(frame=row.frame, shader=f'{row.a:016x}', stage=stages.get(row.b >> 32, 'unknown'),
                        binding=row.b & mask32, source_image=f'{row.c:x}', destination_image=f'{row.d:x}',
                        source_attachments=describe(matching), destination_attachments=describe(destination.values()))
            if include_time:
                edge['ns'] = row.ns
            edges.append(edge)
    return edges


def summarize(lines):
    events = sorted(read_events(lines), key=lambda event: event.ns)
    kinds = Counter(event.kind for event in events)
    writes = defaultdict(list)
    write_types = Counter()
    matched_pools = Counter()
    matched_edges = Counter()
    matched_origins = Counter()
    origins = defaultdict(list)
    for event in events:
        if event.kind == "counter_origin":
            origins[event.a, event.e].append(event)
    unmatched_frames = Counter()
    readers = {}
    pending_textures = Counter()
    retired_textures = []
    compute_targets = defaultdict(list)
    compute_ranges = Counter()
    changed_by_writer = Counter()
    jpeg_matches = 0
    compute_changed = compute_copied = 0
    for row in events:
        if row.kind == "counter_write":
            writes[row.a, row.e].append(row)
            write_types[str(row.c)] += 1
        elif row.kind == "counter_read":
            matches = writes[row.a, row.b]
            counts = readers.setdefault(row.caller, dict(matched=0, unmatched=0, ambiguous=0))
            if len(matches) == 1:
                counts["matched"] += 1
                writer = matches[0]
                pool = format(writer.f, "x")
                matched_pools[pool] += 1
                matched_edges[row.caller, writer.c, pool, row.frame - writer.frame] += 1
                source = origins[writer.a, writer.e]
                if len(source) == 1:
                    origin = source[0]
                    if (origin.frame, origin.caller, origin.b, origin.c) == (
                            writer.frame, writer.caller, writer.b, writer.c):
                        matched_origins[row.caller, origin.caller, writer.c,
                                        writer.frame - origin.d, row.frame - writer.frame] += 1
            elif matches:
                counts["ambiguous"] += 1
            else:
                counts["unmatched"] += 1
                unmatched_frames[row.frame] += 1
        elif row.kind == "texture_copy_queued":
            pending_textures[row.a, row.b] += 1
        elif row.kind == "whole_writeback" and pending_textures[row.a, row.b]:
            pending_textures[row.a, row.b] -= 1
            retired_textures.append((row.a, row.a + row.b))
        elif row.kind == "jpeg_handoff":
            jpeg_matches += any(lo < row.a + row.b and row.a < hi for lo, hi in retired_textures)
        elif row.kind == 'compute_target':
            compute_targets[row.f].append(row)
        elif row.kind == "compute_writeback":
            compute_changed += row.c
            compute_copied += row.d
            if kinds['compute_target']:
                writers = tuple(sorted({f'{target.d:016x}:{target.e}' for target in compute_targets[row.e]
                                        if target.a < row.a + row.b and row.a < target.a + target.b}))
                compute_ranges[writers] += 1
                changed_by_writer[writers] += row.c
    return {
        "frame_range": [min(event.frame for event in events), max(event.frame for event in events)] if events else [],
        "event_counts": dict(kinds),
        "counter_writes_by_type": dict(write_types),
        "counter_reads_by_caller": readers,
        "matched_counter_edges": [
            dict(reader=caller, counter_type=counter_type, pool_generation=pool, frames_later=delta, reads=count)
            for (caller, counter_type, pool, delta), count in sorted(matched_edges.items())
        ],
        "matched_counter_origins": [
            dict(reader=reader, origin=origin, counter_type=counter_type, recorded_to_written_frames=encoded_delay,
                 written_to_read_frames=consumer_delay, reads=count)
            for (reader, origin, counter_type, encoded_delay, consumer_delay), count in sorted(matched_origins.items())
        ],
        "unmatched_counter_reads_by_frame": dict(unmatched_frames),
        "matched_counter_pool_generations": dict(matched_pools),
        "intent_calls": {kind: kinds[kind] for kind in sorted(INTENT)},
        "compute_writeback": dict(ranges=kinds["compute_writeback"],
                                  bytes_changed=compute_changed, bytes_copied=compute_copied),
        'compute_provenance': [dict(writers=list(writers), ranges=count, bytes_changed=changed_by_writer[writers])
                               for writers, count in sorted(compute_ranges.items())],
        'compute_sample_aliases': compute_sample_aliases(events),
        'compute_sample_missing': kinds['compute_sample_missing'],
        'graphics_reads': graphics_reads(events),
        "whole_writebacks_without_matched_texture_copy": kinds["whole_writeback"] - len(retired_textures),
        "pixel_feedback": {
            "texture_copy_queued": kinds["texture_copy_queued"],
            "texture_copy_retired": len(retired_textures),
            "jpeg_handoffs": kinds["jpeg_handoff"],
            "jpeg_handoffs_matching_retired_texture_copy": jpeg_matches,
            "album_texture": kinds["album_texture"],
            "album_cpu_pixels": kinds["album_cpu_pixels"],
        },
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    args = parser.parse_args()
    with args.log.open(encoding="utf-8", errors="replace") as stream:
        result = summarize(stream)
    if not result["event_counts"]:
        parser.error("no feedback events found")
    print(json.dumps(result, indent=2, sort_keys=True))


if __name__ == "__main__":
    main()
