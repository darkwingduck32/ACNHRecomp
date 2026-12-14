"""Verify the pre-encoding selector-2 predictions against recorded HLE calls."""
import argparse
from collections import Counter
import json
from pathlib import Path

from verify import accounting, read_capture

GUARDS = ("uniform_wrapper", "uniform_thunk", "uniform_arguments", "single_bank",
          "enabled_call_entry", "same_buffer", "call_thunk", "child_handle")


def unique(rows, key):
    result = {}
    for row in rows:
        identity = key(row)
        if identity in result:
            raise ValueError(f"Multiple upstream rows identify the same terrain node or call: {identity}")
        result[identity] = row
    return result


def measure(case):
    capture = read_capture(case / "scene.raw")
    frame = capture.frame
    at = lambda kind, stamp: [r for r in capture.rows if r.kind == kind and r.frame == stamp]
    predictions = unique(at(57, frame), lambda r: r.fields[:3])
    observed_binds = unique(at(58, frame), lambda r: r.fields[:3])
    def attempt_identity(row):
        return *row.fields[1:3], row.fields[5]

    attempts = unique((r for r in at(8, frame) if r.subtype == 2 and attempt_identity(r) in predictions),
                      attempt_identity)
    records = unique(at(9, frame), lambda r: r.fields[0])
    replay = unique(at(10, frame + 1), lambda r: r.fields[0])
    observed_calls = unique(at(60, frame), lambda r: r.fields[0])
    calls = []
    bad = Counter()
    banks = Counter()
    for identity, row in predictions.items():
        banks[hex(row.word(1))] += 1
        bad.update(label for bit, label in enumerate(GUARDS) if not row.word(0) & (1 << bit))
        bind = observed_binds.get(identity)
        if (bind is None or bind.fields[3:] != (row.fields[3], row.fields[5], 192) or
                (bind.word(0), bind.word(1), bind.word(2)) != (0, 1, row.word(5))):
            bad["actual_uniform_hle"] += 1
        attempt = attempts.get(identity)
        record = records.get(attempt.fields[0]) if attempt else None
        if not record or record.fields[1:3] != row.fields[3:5] or attempt.word(0) != row.word(5) or attempt.word(1) != 1:
            bad["actual_call_hle"] += 1
            continue
        calls.append(record)
        if observed_calls:
            actual = observed_calls.get(record.fields[0])
            if actual is None or actual.fields[4:] != row.fields[3:5]:
                bad["actual_call_hle"] += 1
        replayed = replay.get(record.fields[0])
        if (replayed is None or replayed.fields[2:4] != (record.fields[2], record.fields[4]) or
                replayed.fields[5] != record.fields[5] or replayed.word(6) != 1 or replayed.word(7) != 1):
            bad["actual_replay"] += 1
    if predictions.keys() != observed_binds.keys():
        bad["unpaired_predicted_and_executed_binds"] = len(predictions.keys() ^ observed_binds.keys())
    indices = [r.fields[3] for r in calls]
    return dict(frame=frame, predicted_pairs=len(predictions), observed_binds=len(observed_binds),
                observed_calls=len(calls), distinct_buffers=len({r.fields[1] for r in calls}),
                distinct_children=len({(r.fields[2], r.fields[4], r.fields[5]) for r in calls}),
                gap_count=sum(b - a != 2 for a, b in zip(indices, indices[1:])),
                first_index=indices[0] if indices else None, last_index=indices[-1] if indices else None,
                bank_words=dict(banks), failed_guards=dict(bad))


def measure_action(case, forced):
    capture = read_capture(case / "scene.raw")
    frame = capture.frame

    def at(kind, stamp=frame):
        return [r for r in capture.rows if r.kind == kind and r.frame == stamp]

    predictions = unique(at(57), lambda r: r.fields[:3])
    direct = at(59)
    binds = at(58)
    calls = at(60)
    if len(direct) != 358 or len(predictions) != len(direct) or binds or calls:
        raise ValueError(f"Expected 358 direct pairs and no original HLE entries, got {len(direct)} direct, "
                         f"{len(predictions)} predictions, {len(binds)} bind HLEs and {len(calls)} call HLEs")
    members = at(16)
    if [r.fields[0] for r in members] != [r.fields[0] for r in direct]:
        raise ValueError("The native marker changed the direct member sequence")
    for action, member in zip(direct, members):
        prediction = predictions.get(action.fields[1:4])
        if (prediction is None or prediction.word(0) != 0xFF or
                (prediction.fields[3], prediction.fields[5]) != action.fields[4:] or
                member.fields[1] != prediction.fields[4]):
            raise ValueError("A direct pair differs from its exact pre-encoding prediction")
    span, = [r for r in at(15, frame + 1) if r.word(21) and r.word(23)]
    if span.subtype != (7 if forced else 0):
        raise ValueError(f"Expected {'forced fallback' if forced else 'native depth'}, observed status {span.subtype}")
    stats = accounting(capture.rows, frame, span)
    if (stats["unknown_records"] or stats["physical_native_markers"] != 1 or
            stats["guest_attempts"] != 4360 or stats["compact_recording_savings"] != 715):
        raise ValueError("The diagnostic changed recording outside the one verified span")

    uniform_replay = at(61, frame + 1)
    expected = enumerate(direct) if forced else [(len(direct) - 1, direct[-1])]
    expected_uniforms = [(action.fields[0], span.fields[1], index, action.fields[5], action.fields[5], 192)
                         for index, action in expected]
    if ([r.fields for r in uniform_replay] != expected_uniforms or
            any(r.subtype != int(not forced) for r in uniform_replay)):
        raise ValueError("Vertex bank 1 differs from the original uniform sequence or final state")
    return dict(frame=frame, direct_pairs=len(direct), original_uniform_hle_entries=len(binds),
                original_call_hle_entries=len(calls), avoided_uniform_hle_entries=len(direct),
                avoided_call_hle_entries=len(direct), fallback=forced, stock_uniforms_applied=len(uniform_replay),
                **stats)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("case", type=Path)
    parser.add_argument("--action", action="store_true")
    parser.add_argument("--forced-fallback", action="store_true")
    args = parser.parse_args()
    if args.forced_fallback and not args.action:
        parser.error("--forced-fallback requires --action")
    report = measure_action(args.case, args.forced_fallback) if args.action else measure(args.case)
    filename = "upstream-action-report.json" if args.action else "upstream-preflight-report.json"
    (args.case / filename).write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(report))
    if not args.action and (report["predicted_pairs"] != 358 or report["distinct_buffers"] != 1 or
            report["distinct_children"] != 1 or report["gap_count"] or report["failed_guards"]):
        raise ValueError("The pre-encoding candidate does not match the complete observed stock span")


if __name__ == "__main__":
    main()
