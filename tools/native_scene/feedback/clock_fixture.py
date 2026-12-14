"""Export exact stock clock observations for the CPU-only frame-clock test."""
from argparse import ArgumentParser
from collections import defaultdict
from pathlib import Path

from .clock_report import audit
from .report import read_events


def records(case, session):
    audit_rows = audit(case)['reader_joins']
    pairs = defaultdict(dict)
    for row in audit_rows:
        pairs[row['completion_frame']][row['stage']] = row
    writes, reads = {}, {}
    with (case / 'stdout.log').open(encoding='utf-8', errors='replace') as log:
        for row in read_events(log):
            if row.kind == 'counter_write':
                writes[row.frame, row.a, row.e] = row.ns
            elif row.kind == 'counter_read':
                reads[row.frame, row.caller, row.a, row.b] = row.ns

    for frame, stages in sorted(pairs.items()):
        begin, scene, end, final = (stages[key] for key in ('frame_begin', 'scene_begin', 'scene_end', 'frame_end'))
        ordered = (begin, scene, end, final)
        consume_frame = begin['consume_frame']
        addresses = tuple(int(row['cpu_address'], 16) for row in ordered)
        stamps = tuple(row['timestamp_ns'] for row in ordered)
        publish = max(writes[frame, address, time] for address, time in zip(addresses, stamps, strict=True))
        earliest_read = min(reads[consume_frame, row['reader'], address, time]
                            for row, address, time in zip(ordered, addresses, stamps, strict=True))
        if publish >= earliest_read:
            raise ValueError(f'The recorded writes were unavailable at reader frame {consume_frame}')
        yield (session, scene['encode_frame'], frame, consume_frame, addresses[0], addresses[1],
               int(begin['pool_generation'], 16), int(scene['pool_generation'], 16),
               *stamps, publish, earliest_read)


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path)
    parser.add_argument('cases', type=Path, nargs='+')
    args = parser.parse_args()
    try:
        rows = [row for session, case in enumerate(args.cases, 1) for row in records(case, session)]
        args.output.write_text(''.join(' '.join(map(str, row)) + '\n' for row in rows), encoding='ascii')
    except (KeyError, OSError, ValueError) as error:
        parser.error(str(error))
    print(f'Exported {len(rows)} complete stock clock records')


if __name__ == '__main__':
    main()
