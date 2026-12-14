"""Report turn order between a terrain producer, pass, and the observed scheduler join."""
from argparse import ArgumentParser
from collections import Counter
import json
from pathlib import Path

from ..capture import read_capture


def summarize(capture):
    frame_rows = [(index, row) for index, row in enumerate(capture.rows) if row.frame == capture.frame]
    passes = [index for index, row in frame_rows if row.kind == 7 and row.fields[5] == 0x386D430]
    dispatches = [(index, row.fields[:2]) for index, row in frame_rows if row.kind == 30 and row.subtype == 1]
    joins = [(index, row.fields[:2]) for index, row in frame_rows if row.kind == 30 and row.subtype == 2]
    if len(passes) != 1 or not dispatches or not joins:
        raise ValueError('capture requires one main terrain pass and a worker timeline')
    pass_start = passes[0]
    latest = {}
    producer_threads = Counter()
    consumer_threads = Counter()
    last_accept = None
    producers_after_pass = 0
    unmatched = 0
    for index, row in frame_rows:
        key = row.fields[:2]
        if row.kind == 1:
            latest[key] = index
            producer_threads[row.word(30)] += 1
        elif row.kind == 2 and row.word(31):
            consumer_threads[row.word(30)] += 1
            last_accept = index
            if key not in latest:
                unmatched += 1
            elif latest[key] >= pass_start:
                producers_after_pass += 1
    if last_accept is None or 0 in producer_threads or 0 in consumer_threads:
        raise ValueError('terrain producer or consumer thread stamps are absent')
    return dict(frame=capture.frame, pass_start_row=pass_start, last_accept_row=last_accept,
                distinct_producer_nodes=len(latest), producer_threads=producer_threads,
                consumer_threads=consumer_threads, unmatched_in_frame=unmatched,
                accepted_with_enqueue_after_pass_start=producers_after_pass,
                dispatch_rows=[index for index, _ in dispatches],
                join_rows=[index for index, _ in joins],
                joins_after_accepts=sum(index > last_accept for index, _ in joins))


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path)
    parser.add_argument('--frame', type=int)
    args = parser.parse_args()
    print(json.dumps(summarize(read_capture(args.capture, frame=args.frame)), indent=2))


if __name__ == '__main__':
    main()
