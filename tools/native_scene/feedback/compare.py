"""Compare the color-cut feedback against two independent stock replays."""

import argparse
from collections import Counter, defaultdict
import json
from pathlib import Path

if __package__:
    from .report import compute_sample_aliases, graphics_reads, read_events
else:
    from report import compute_sample_aliases, graphics_reads, read_events


def retirements(events, first, last):
    targets = defaultdict(list)
    digests = defaultdict(list)
    for row in events:
        if row.kind == 'compute_target' and first <= row.frame <= last:
            targets[row.f].append(row)
        elif row.kind == 'compute_writeback_digest':
            digests[row.frame, row.e, row.a, row.b, row.c, row.f].append(row.d)

    ranges = defaultdict(Counter)
    for row in events:
        if row.kind != 'compute_writeback':
            continue
        writers = tuple(sorted({(target.frame, f'{target.d:016x}', target.e, target.b, row.a - target.a)
                                for target in targets[row.e]
                                if target.a < row.a + row.b and row.a < target.a + target.b}))
        if not writers:
            continue
        matches = digests[row.frame, row.e, row.a, row.b, row.c, row.d]
        if len(matches) != 1:
            raise ValueError(f'Expected a unique writeback digest for frame {row.frame}, slot {row.e:x}')
        ranges[row.b, writers][row.c, row.d, matches[0]] += 1
    if not ranges or {writer[0] for _, writers in ranges for writer in writers} != set(range(first, last + 1)):
        raise ValueError('Compute writeback provenance did not cover each scoped replay frame')
    return ranges


def attachment_signature(views):
    return tuple(sorted((view['depth'], view['format'], view['width'], view['height'], view['level'], view['layer'])
                        for view in views))


def resource_paths(events, first, last):
    scoped = [row for row in events if first <= row.frame <= last]
    shaders = {(row.frame, f'{row.d:016x}') for row in scoped if row.kind == 'compute_target'}
    reads = defaultdict(list)
    for edge in graphics_reads(scoped, include_time=True):
        reads[edge['frame'], edge['destination_image']].append(edge)
    views = defaultdict(set)
    attached = defaultdict(set)
    storage = defaultdict(set)
    frontier = {}
    for row in scoped:
        if row.kind == 'compute_view':
            key = row.frame, f'{row.a:016x}', row.b, f'{row.d:x}'
            views[key].add((row.e, row.f))
        elif row.kind == 'compute_sample' and (row.frame, f'{row.a:016x}') in shaders:
            frontier[row.frame, f'{row.d:x}'] = row.ns
        elif row.kind == 'render_target':
            attached[row.frame, f'{row.b:x}'].add((row.d, row.c, row.e, row.f))
        elif row.kind == 'texture_storage':
            storage[row.frame, f'{row.b:x}'].add((row.c, row.d, row.e))

    samples = Counter()
    aliases = Counter()
    edges = Counter()
    for sample in compute_sample_aliases(scoped):
        frame, shader = sample['frame'], sample['shader']
        if (frame, shader) not in shaders:
            continue
        signature = attachment_signature(sample['attachment_views'])
        actual_views = tuple(sorted(views[frame, shader, sample['binding'], sample['image']]))
        samples[frame, shader, sample['binding'], sample['format'], sample['depth_comparison'], signature,
                actual_views] += 1
        sampled_ranges = storage[frame, sample['image']]
        for alias in sample['overlapping_storage_images']:
            relative_ranges = {(start - other_start, size, other_size)
                               for start, size, pool in storage[frame, alias]
                               for other_start, other_size, other_pool in sampled_ranges
                               if pool == other_pool and start < other_start + other_size and other_start < start + size}
            aliases[frame, shader, sample['binding'], tuple(sorted(attached[frame, alias])),
                    tuple(sorted(relative_ranges))] += 1
    visited = {}
    compared = set()
    while frontier:
        destination, before = frontier.popitem()
        if visited.get(destination, 0) >= before:
            continue
        visited[destination] = before
        for index, edge in enumerate(reads[destination]):
            if edge['ns'] >= before or (destination, index) in compared:
                continue
            compared.add((destination, index))
            edges[edge['frame'], edge['shader'], edge['stage'], edge['binding'],
                  attachment_signature(edge['source_attachments']), attachment_signature(edge['destination_attachments'])] += 1
            source = edge['frame'], edge['source_image']
            if edge['ns'] > max(visited.get(source, 0), frontier.get(source, 0)):
                frontier[source] = edge['ns']
    missing = Counter((row.frame, f'{row.a:016x}', row.b, bool(row.c), bool(row.f)) for row in scoped
                      if row.kind == 'compute_sample_missing' and (row.frame, f'{row.a:016x}') in shaders)
    limits = sum(row.kind == 'graphics_read_limit' for row in scoped)
    if not samples:
        raise ValueError('No traced resource reads feed the observed compute writers')
    return dict(compute_samples=samples, missing_compute_samples=missing, graphics_ancestors=edges,
                guest_storage_aliases=aliases), limits


def count_summary(successive):
    return [dict(ranges=sum(by_result.values()), bytes_changed=sum(n * key[0] for key, n in by_result.items()),
                 bytes_copied=sum(n * key[1] for key, n in by_result.items())) for by_result in successive]


def compare(capture_logs, first, last):
    events = [sorted(read_events(log), key=lambda row: row.ns) for log in capture_logs]
    trial = [retirements(rows, first, last) for rows in events]
    paths, limits = zip(*(resource_paths(rows, first, last) for rows in events))
    stable = matching = stable_nonempty = matching_nonempty = 0
    mismatch = []
    variable = []
    for key in sorted(set().union(*trial)):
        baseline, repeat, cut = successive = [rows.get(key, Counter()) for rows in trial]
        size, writers = key
        if baseline != repeat or not baseline:
            variable.append(dict(size=size, writers=writers, counts=count_summary(successive)))
            continue
        nonempty = sum(n for (_, copied, _), n in baseline.items() if copied)
        stable += sum(baseline.values())
        stable_nonempty += nonempty
        if baseline == cut:
            matching += sum(baseline.values())
            matching_nonempty += nonempty
        else:
            mismatch.append(dict(size=size, writers=writers, counts=count_summary(successive)))
    path_comparison = {}
    for label in paths[0]:
        baseline, repeat, cut = [row[label] for row in paths]
        path_comparison[label] = dict(stock_controls_agree=baseline == repeat and not any(limits[:2]),
                                      cut_matches_stock=baseline == repeat == cut and not any(limits),
                                      observed_counts=[sum(values.values()) for values in (baseline, repeat, cut)])
    ambiguous = [sum(sum(values.values()) for (_, writers), values in capture.items() if len(writers) > 1)
                 for capture in trial]
    return dict(replay_frames=[first, last], graphics_read_limits=limits, resource_paths=path_comparison,
                writeback_ranges_with_multiple_candidate_writers=ambiguous,
                stable_stock_writeback_ranges=stable, matching_cut_writeback_ranges=matching,
                stable_stock_nonempty_ranges=stable_nonempty, matching_cut_nonempty_ranges=matching_nonempty,
                mismatched_stable_ranges=mismatch, ranges_without_stable_stock_content=variable)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for label in ('stock', 'stock_repeat', 'cut'):
        parser.add_argument(label, type=Path, help='Capture stdout.log file')
    parser.add_argument('--first', type=int, default=1380)
    parser.add_argument('--last', type=int, default=1382)
    args = parser.parse_args()
    if args.first < 0 or args.last < args.first:
        parser.error('Choose an ordered nonnegative replay window')
    logs = [path.read_text(encoding='utf-8', errors='replace').splitlines()
            for path in (args.stock, args.stock_repeat, args.cut)]
    print(json.dumps(compare(logs, args.first, args.last), indent=2, sort_keys=True))


if __name__ == '__main__':
    main()
