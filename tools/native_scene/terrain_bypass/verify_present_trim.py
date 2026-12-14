"""Verify the three-frame Base_0 color omission and its stock replay controls."""
import argparse
from collections import Counter, defaultdict
import json
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[3]))
from tools.native_scene.capture import read_capture


OUTCOMES = {"trim": 0, "late": 2, "forced-stock": 3}
LIVE_PREFIX = 'native terrain trim live '


def measure_live(case, mode, first, count, shape_names=()):
    with (case / 'stdout.log').open(encoding='utf-8', errors='replace') as log:
        rows = [tuple(map(int, row.split())) for line in log if (row := line.partition(LIVE_PREFIX)[2])]
    widths = {len(row) for row in rows}
    legacy = widths == {15} and not shape_names
    if ((not legacy and widths != {16 + 2 * (len(shape_names) if shape_names else 1)}) or
            [row[0] for row in rows] != list(range(first + 1, first + count + 1))):
        raise ValueError('Expected one ordered trim summary for each live replay frame')
    spans = leaves = direct = omitted = 0
    actual_fallback = 0
    totals = Counter()
    shape_totals = Counter()
    shape_cut = Counter()
    for row in rows:
        replay, ready, source, markers, record_pairs, direct_pairs, skipped, *decisions = row[:15]
        if ready != replay or source + 1 != replay or not markers or not record_pairs or direct_pairs > record_pairs:
            raise ValueError(f'Live trim lacked an exact ready source or compact recording at replay {replay}')
        if (sum(decisions) != markers or skipped > record_pairs or
                (mode == 'forced-stock' and (decisions[3] != markers or skipped)) or
                (mode == 'trim' and decisions[3]) or
                (legacy and mode == 'trim' and skipped != record_pairs)):
            raise ValueError(f'Unexpected live trim decisions at replay {replay}: {decisions}')
        if not legacy:
            fallback, *shapes = row[15:]
            if (fallback != record_pairs - skipped or sum(shapes[0::2]) != record_pairs or sum(shapes[1::2]) != skipped or
                    any(cut > planned for planned, cut in zip(shapes[0::2], shapes[1::2]))):
                raise ValueError(f'Live trim fallback draw count or shape accounting changed at replay {replay}')
            actual_fallback += fallback
            shape_totals.update(dict(enumerate(shapes[0::2])))
            shape_cut.update(dict(enumerate(shapes[1::2])))
        totals.update(dict(enumerate(decisions)))
        spans += markers
        leaves += record_pairs
        direct += direct_pairs
        omitted += skipped
    if mode == 'trim' and not omitted:
        raise ValueError('No planned color leaves were omitted')
    report = dict(mode=mode, frames=count, first_source_frame=first, last_source_frame=first + count - 1,
                  prepared_color_leaves_omitted=omitted, physical_markers=spans, direct_recording_pairs=direct,
                  scoped_physical_recording_savings=2 * leaves - spans, stock_fallback_leaves=leaves - omitted)
    if not legacy:
        names = shape_names or ('FldUnit/Base_0',)
        if any(not shape_totals[slot] or (mode == 'trim' and not shape_cut[slot]) for slot in range(len(names))):
            raise ValueError('A certified shape did not reach the measured live mode')
        report.update(actual_stock_fallback_draws=actual_fallback, marker_decisions=dict(sorted(totals.items())),
                      color_shapes={name: dict(recorded=shape_totals[slot], omitted=shape_cut[slot])
                                    for slot, name in enumerate(names)})
    return report


def measure(case, mode, depth_omitted=frozenset()):
    capture = read_capture(case / "scene.raw")
    frames = set(range(capture.frame, capture.frame + 3))
    marks = [row for row in capture.rows if row.kind == 66]
    if not marks or {row.frame for row in marks} != frames or any(row.subtype != OUTCOMES[mode] for row in marks):
        raise ValueError(f"Expected {mode} marker decisions on three frames, observed "
                         f"{[(row.frame, row.subtype, row.fields[4]) for row in marks]}")
    attempts = {row.fields[0]: row for row in capture.rows if row.kind == 8}
    member = {row.fields[0]: row for row in capture.rows if row.kind == 16 and attempts[row.fields[0]].subtype == 0}
    seals = {row.fields[0]: row for row in capture.rows if row.kind == 12}
    replayed = [row for row in capture.rows if row.kind == 10]
    uniform_replay = [row for row in capture.rows if row.kind == 61]
    predictions = {(row.frame, *row.fields): row for row in capture.rows if row.kind == 57}
    direct = {row.fields[0]: row for row in capture.rows if row.kind == 59}
    pending_binds, original_bind_hle = set(), set()
    for row in capture.rows:
        if row.kind == 58:
            pending_binds.add((row.frame, *row.fields[:3]))
        elif row.kind == 8:
            key = row.frame, *row.fields[1:3], row.fields[5]
            if key in pending_binds:
                original_bind_hle.add(row.fields[0])
                pending_binds.remove(key)
    original_call_hle = {row.fields[0] for row in capture.rows if row.kind == 60}
    if direct.keys() & original_call_hle:
        raise ValueError("An upstream direct pair also entered the original stock CallCommands HLE")
    frames_counts = Counter()
    shape_counts = defaultdict(Counter)
    targeted = set()
    stock_depth = Counter()

    for mark in marks:
        first, parent, captured_frame, prepared, count, handle = mark.fields
        source = mark.word(3) | mark.word(4) << 32
        if (captured_frame + 1 != mark.frame or prepared != (0 if mode == "late" else mark.frame) or
                source != (0 if mode == "late" else captured_frame)):
            raise ValueError("The marker and prepared image do not identify the expected frame")
        if mark.word(0) != 3 or mark.word(1) != 1:
            raise ValueError("The diagnosed color marker would change stock depth or stencil")
        seal = seals[first]
        compact = [r for r in member.values() if r.frame == captured_frame and
                   seals[r.fields[0]].fields[1:4] == seal.fields[1:4]]
        sequences = [row.fields[0] for row in compact]
        slot = mark.word(5)
        if len(sequences) != count or not sequences or sequences[0] != first or any(
                attempts[seq].subtype != 0 or member[seq].fields[1] != handle or member[seq].word(2) != slot
                for seq in sequences):
            raise ValueError("The decision does not cover the original scoped color calls exactly")
        if targeted.intersection(sequences):
            raise ValueError("A single original call was selected by multiple markers")
        targeted.update(sequences)
        frames_counts[mark.frame] += count
        shape_counts[mark.frame][slot] += count

        actual = [row for row in replayed if row.frame == mark.frame and row.fields[0] in sequences]
        wanted = [] if mode == "trim" else sequences
        if [row.fields[0] for row in actual] != wanted:
            raise ValueError("Selected stock leaves were omitted or replayed out of order")
        for row in actual:
            recorded = member[row.fields[0]]
            if (row.fields[1:4] != (parent, handle, recorded.fields[3]) or row.fields[5] != recorded.fields[4] or
                    row.word(6) != 1 or row.word(7) != 1):
                raise ValueError("Fallback changed the original child's handle, fingerprint, epoch, or draw count")

        applied = [row for row in uniform_replay if row.frame == mark.frame and row.fields[0] in sequences]
        indices = (count - 1,) if mode == "trim" else range(count)
        expected = []
        for index in indices:
            source = compact[index]
            address = source.word(0) | source.word(1) << 32
            expected.append((source.fields[0], parent, index, address, address, 192))
        if [row.fields for row in applied] != expected or any(row.subtype != int(mode == "trim") for row in applied):
            raise ValueError("Stock vertex bank-1 state was not restored in order")

    if targeted != set(member):
        raise ValueError("A compact color marker did not reach the measured replay")
    measured_binds = 0
    for seq in targeted:
        attempt = attempts[seq]
        node = (attempt.frame, *attempt.fields[1:3], attempt.fields[5])
        has_bind = seq in original_bind_hle
        measured_binds += has_bind
        if seq in direct:
            applied = direct[seq]
            recorded = member[seq]
            address = recorded.word(0) | recorded.word(1) << 32
            predicted = predictions.get((*node, applied.fields[4], recorded.fields[1], address))
            if (has_bind or predicted is None or predicted.word(0) != 0xFF or
                    (applied.frame, *applied.fields[1:4]) != node or
                    applied.fields[4:] != (seals[seq].fields[2], address)):
                raise ValueError("A direct marker member differs from its exact pre-encoding prediction")
        elif not has_bind or seq not in original_call_hle:
            raise ValueError("A non-direct marker lacks its original HLE pair")

    for frame in frames:
        replay_sequences = {r.fields[0] for r in replayed if r.frame == frame and r.word(7) == 1}
        expected_depth = {seq for seq, row in attempts.items() if row.frame == frame - 1 and row.subtype == 2 and
                          seq in seals and seq not in depth_omitted}
        if not expected_depth or not expected_depth <= replay_sequences:
            raise ValueError(f"A measured stock depth leaf was lost at frame {frame}")
        stock_depth[frame] = len(expected_depth)
    return dict(source_center_frame=capture.frame, mode=mode, targeted_pairs_by_replay_frame=dict(sorted(frames_counts.items())),
                prepared_color_leaves_omitted=sum(frames_counts.values()) if mode == "trim" else 0,
                direct_recording_pairs=len(direct.keys() & targeted), original_uniform_hle_entries=measured_binds,
                original_call_hle_entries=len(original_call_hle & targeted), physical_markers=len(marks),
                scoped_physical_recording_savings=2 * len(targeted) - len(marks),
                shape_slots_by_replay_frame={frame: dict(sorted(counts.items())) for frame, counts in sorted(shape_counts.items())},
                stock_depth_leaves_by_replay_frame=dict(sorted(stock_depth.items())))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("case", type=Path)
    parser.add_argument("--mode", choices=OUTCOMES, default="trim")
    parser.add_argument("--frames", type=int, help="Verify this many raw-free live source frames")
    parser.add_argument("--frame", type=int, default=1380, help="First raw-free live source frame")
    parser.add_argument("--color-witness", type=Path, help="Shape census used by the raw-free composed player")
    args = parser.parse_args()
    if args.frames is not None and (args.frames < 1 or args.frame < 2 or args.mode == 'late'):
        parser.error('Choose a positive raw-free live frame window and an early mode')
    names = []
    if args.color_witness is not None:
        if args.frames is None:
            parser.error('--color-witness requires --frames')
        from overlay import ROOT
        from present_overlay import covered_color_shapes

        signatures = covered_color_shapes(args.color_witness, ROOT / 'private/game/romfs')
        names = ['FldUnit/Base_0', *('/'.join(entry[:3]) for entry in signatures)]
    report = (measure(args.case, args.mode) if args.frames is None
              else measure_live(args.case, args.mode, args.frame, args.frames, names))
    (args.case / "present-trim.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(report))


if __name__ == "__main__":
    main()
