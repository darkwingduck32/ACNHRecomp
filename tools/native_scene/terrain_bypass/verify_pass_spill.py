"""Verify that a real host-frame rollover retains the recorded terrain pass and entity IDs."""

import argparse
from collections import Counter
import json
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[3]))
from tools.native_scene.capture import read_capture


def measure(case):
    capture = read_capture(case / 'scene.raw')
    rows = capture.rows
    observed = set()
    attempts = {}
    for row in rows:
        if row.kind == 69 and row.fields[0] == row.frame + 1:
            observed.add((row.frame, row.subtype, *row.fields[1:]))
        elif row.kind == 8:
            seq, manager, node, state, caller, scope = row.fields
            if (row.frame, row.subtype, scope, manager, node, state, caller) in observed:
                attempts[seq] = row
    direct = {row.fields[0]: row for row in rows if row.kind == 59 and row.fields[0] in attempts}
    if not direct:
        raise ValueError('No measured direct pair crossed an actual host-frame rollover')
    seals = {row.fields[0]: row for row in rows if row.kind == 12}
    replays = {(seals[row.fields[0]].fields[1:4], row.frame): row
               for row in rows if row.kind in (15, 66) and row.fields[0] in seals}
    by_selector = Counter()
    for seq, action in direct.items():
        attempt = attempts[seq]
        _, manager, node, _, _, scope = attempt.fields
        if (action.frame, *action.fields[1:4]) != (attempt.frame, manager, node, scope):
            raise ValueError('A spilled pair changed source frame, pass identity or entity')
        seal = seals.get(seq)
        if seal is None or seal.subtype != 1:
            raise ValueError('The spill marker was not retained in the sealed command list')
        replay = replays.get((seal.fields[1:4], attempt.frame + 1))
        if replay is None or replay.fields[2] != attempt.frame:
            raise ValueError('A spilled marker did not reach its exact original source’s replay')
        by_selector[attempt.subtype] += 1
    return dict(source_host_rollovers=len(observed), exact_spilled_pairs=len(direct), by_selector=dict(by_selector))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('case', type=Path)
    args = parser.parse_args()
    report = measure(args.case)
    (args.case / 'pass-spill.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    print(json.dumps(report))


if __name__ == '__main__':
    main()
