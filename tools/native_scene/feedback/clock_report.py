"""Join the four observed guest counter readers to their completed report stages."""

from argparse import ArgumentParser
from collections import Counter, defaultdict
import json
from pathlib import Path
from statistics import median
from struct import Struct


from .report import read_events


STAGES = {
    'main+3b0efcc': ('frame_begin', 'main+37b8e3c', 16, 0),
    'main+389c700': ('scene_begin', 'main+3a03ecc', 0, 1),
    'main+389c664': ('scene_end', 'main+3a03ecc', 0, 1),
    'main+3b0efe8': ('frame_end', 'main+37b8f64', 0, 0),
}
RECORD = Struct('<QQQ')


def unique(events, what):
    if len(events) != 1:
        raise ValueError(f'{what} expected once, found {len(events)}')
    return events[0]


def audit(case):
    with (case / 'stdout.log').open(encoding='utf-8', errors='replace') as log:
        events = sorted(read_events(log), key=lambda entry: entry.ns)
    grouped = defaultdict(lambda: defaultdict(list))
    origins = defaultdict(list)
    writes = defaultdict(list)
    record_calls = defaultdict(list)
    for event in events:
        grouped[event.frame][event.kind].append(event)
        if event.kind == 'counter_origin':
            origins[event.a, event.e].append(event)
        elif event.kind == 'counter_write':
            writes[event.a, event.e].append(event)
        elif event.kind == 'counter_record':
            record_calls[event.frame, event.caller, event.a, event.b, event.c].append(event)

    present = {frame: ns for frame, ns, _ in RECORD.iter_unpack((case / 'guest-present.bin').read_bytes())}
    stages_at_write = defaultdict(dict)
    missing = Counter()
    readers = []
    for frame, row in sorted(grouped.items()):
        if {entry.caller for entry in row['counter_read']} != STAGES.keys():
            raise ValueError(f'{case.name} has a different reader set at frame {frame}')
        for reader, (name, site, report_type, encode_lag) in STAGES.items():
            read = unique([event for event in row['counter_read'] if event.caller == reader], f'{reader}@{frame}')
            key = read.a, read.b
            if not writes[key]:
                missing[frame] += 1
                continue
            write = unique(writes[key], f'write for {reader}@{frame}')
            origin = unique(origins[key], f'origin for {reader}@{frame}')
            if (write.caller != site or write.c != report_type or origin.c != report_type or
                    write.frame != frame - 1 or origin.frame != write.frame or origin.d != write.frame - encode_lag or
                    not write.ns <= origin.ns < read.ns or write.e > write.ns or write.b != origin.b or not write.f):
                raise ValueError(f'counter provenance changed for {reader}@{frame}')
            if origin.d in grouped:
                record = unique(record_calls[origin.d, site, origin.b, report_type, origin.f],
                                f'record for {reader}@{frame}')
                if not record.ns <= write.e:
                    raise ValueError(f'counter wrote before encoding for {reader}@{frame}')
            stages_at_write[write.frame][name] = write
            readers.append(dict(stage=name, reader=reader, producer=site, report_type=report_type,
                                encode_frame=origin.d, completion_frame=write.frame, consume_frame=frame,
                                cpu_address=f'{write.a:x}', pool_generation=f'{write.f:x}',
                                counter_value=write.d, timestamp_ns=write.e))

    if missing != {min(grouped): 4}:
        raise ValueError(f'counter reads were lost inside the observation window {missing}')
    timelines = []
    for frame, stage in sorted(stages_at_write.items()):
        if len(stage) != 4:
            raise ValueError(f'missing timestamp stages at frame {frame}')
        for begin, end in (('frame_begin', 'frame_end'), ('scene_begin', 'scene_end')):
            first, last = stage[begin], stage[end]
            if first.f != last.f or first.a + 16 != last.a or first.b + 16 != last.b:
                raise ValueError(f'counter pair does not share its report storage at frame {frame}')
        events_for_frame = grouped[frame]
        fence = unique(events_for_frame['fence'], 'window frame fence')
        acquire = unique(events_for_frame['window_acquire'], 'window acquire')
        before_draw = [event for event in events_for_frame['counter_read'] if event.caller.startswith('main+3b0ef')]
        present_entry = present[frame]
        ordered = [acquire.ns, *[event.ns for event in before_draw],
                   *[stage[name].e for name, *_ in STAGES.values()], fence.ns, present_entry]
        if any(before >= after for before, after in zip(ordered, ordered[1:])):
            raise ValueError(f'timestamp stage order changed at frame {frame}')
        first, second, third, fourth = ordered[-6:-2]
        timelines.append(dict(frame=frame, frame_duration_ms=(fourth - first) / 1e6,
                              scene_duration_ms=(third - second) / 1e6,
                              frame_begin_to_scene_begin_us=(second - first) / 1e3,
                              scene_end_to_frame_end_us=(fourth - third) / 1e3,
                              frame_end_to_guest_present_ms=(present_entry - fourth) / 1e6))
    stats = {name: dict(min=min(row[name] for row in timelines), median=median(row[name] for row in timelines),
                        max=max(row[name] for row in timelines)) for name in timelines[0] if name != 'frame'}
    return dict(case=case.name, observed_frames=list(range(min(grouped), max(grouped) + 1)),
                first_frame_reads_without_in_window_origin=4, matched=len(readers),
                stage_stats=stats, timelines=timelines, reader_joins=readers)


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path)
    parser.add_argument('cases', type=Path, nargs='+')
    args = parser.parse_args()
    args.output.write_text(json.dumps([audit(case) for case in args.cases], indent=2) + '\n', encoding='utf-8')


if __name__ == '__main__':
    main()
