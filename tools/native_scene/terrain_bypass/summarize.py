"""Join the local live reference capture to recorder and replay evidence."""
import argparse
from collections import Counter, defaultdict
import json
from pathlib import Path
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
sys.path.insert(0, str(ROOT))
from tools.native_scene.bfres_geometry import decode_geometry, model_sections
from tools.native_scene.capture import read_capture

ASSET_NAMES = {"FldUnit", "Base_0"}
INDEXED = 25  # Cmd::DrawElements + 1 in the pinned recorder


def expected_mesh():
    path = ROOT / "private/game/romfs/Model/FldUnit.Nin_NX_NVN.zs"
    archive, model, shape = "output.bfres", "Base_0", "Base_0__mGrass"
    sections = model_sections(path, archive, model)
    if len(sections) != 1 or sections[0].name != shape or sections[0].mesh_count != 1:
        raise ValueError("Base_0 must resolve to a single BFRES grass mesh")
    mesh = decode_geometry(path, archive, model, shape, 0)
    return len(mesh.indices)


def child_shape(record):
    return tuple(record.word(i) for i in range(11))


def matching_leaf(row, index_count):
    size, blobs, calls, compute, op, mode, index_type, count, base_vertex, base_instance, instances = child_shape(row)
    return (size, blobs, calls, compute, op, count, base_vertex, base_instance, instances) == (
        1, 0, 0, 0, INDEXED, index_count, 0, 0, 1)


def pipeline_key(row, program):
    stages = tuple(f"{program.word(i + 1):08x}{program.word(i):08x}" for i in (2, 4))
    return (stages, row.word(1), row.word(2), row.word(4), row.word(5),
            tuple(row.word(i) for i in range(8, 17)),
            tuple(row.word(i) for i in range(17, 26)),
            tuple(row.word(i) for i in range(26, 30)), row.word(31))


def summarize(capture, identity, index_count):
    frame = capture.frame
    producers = defaultdict(set)
    rows_by_kind = defaultdict(lambda: defaultdict(list))
    attempts = []
    counter_rows = {}
    diagnostics = {}
    for row in capture.rows:
        if row.kind == 1:
            # Compare portable live-name evidence only after tying it to a producer earlier in this frame.
            _, _, model, resource, _, caller = row.fields
            if row.frame == frame and caller == 0x146AA8C:
                producers[row.fields[:2]].add((model, resource))
        elif row.kind == 8 and row.frame == frame:
            attempts.append((row, tuple(producers[row.fields[1:3]])))
        elif row.kind in (9, 10, 12, 13):
            rows_by_kind[row.kind][row.fields[0]].append(row)
        elif row.kind == 11:
            counter_rows[row.frame] = (*row.fields, row.word(0) | (row.word(1) << 32))
        elif row.kind == 14:
            diagnostics[row.fields[0]] = row

    reasons = Counter()
    accepted = Counter(row.subtype for row in capture.rows if row.kind == 2 and row.frame == frame)
    controls = Counter()
    shapes = Counter()
    selected = defaultdict(Counter)
    resources = Counter()
    guards = Counter()
    cut_state = Counter()
    for attempt, source in attempts:
        sequence = attempt.fields[0]
        selector = attempt.subtype
        controls["attempts"] += 1
        records, sealed, replay, programs = (rows_by_kind[kind][sequence] for kind in (9, 12, 10, 13))
        controls["recorded"] += len(records)
        controls["sealed"] += len(sealed)
        controls["replay_hits"] += len(replay)
        controls["replay_draws"] += sum(row.word(7) for row in replay)
        if len(source) != 1:
            reasons["no unique earlier same-frame producer"] += 1
            continue
        resource = source[0][1]
        evidence = identity.get(hex(resource), {})
        names = tuple(evidence.get("candidates", ()))
        if not ASSET_NAMES.issubset(names):
            reasons["other resource"] += 1
            continue
        resources[hex(resource)] += 1
        selected[selector]["producer_matched"] += 1
        diagnostic = diagnostics.get(sequence)
        if diagnostic is not None:
            guard_key = tuple(bool(diagnostic.word(i)) for i in range(5))
            guards[guard_key] += 1
            cut_state[tuple(hex(v) for v in diagnostic.fields[3:6])] += 1
            selected[selector]["diagnostic_eligible"] += diagnostic.word(4)
            if diagnostic.subtype == 1:
                if records or sealed or replay:
                    raise ValueError("suppressed command appeared in stock recording or replay")
                controls["suppressed"] += 1
                selected[selector]["diagnostic_suppressed"] += 1
                continue
        if len(records) != 1:
            reasons["no unique stock recording"] += 1
            continue
        record, = records
        shapes[(selector, child_shape(record))] += 1
        if not matching_leaf(record, index_count):
            reasons["nonmatching indexed child"] += 1
            continue
        selected[selector]["matching_leaf"] += 1
        if len(sealed) != 1 or len(replay) != 1 or len(programs) != 1:
            reasons["record was not uniquely sealed and replayed"] += 1
            continue
        seal, = sealed
        draw, = replay
        pipeline, = programs
        _, buffer, handle, index, digest, epoch = record.fields
        if (seal.fields[2:4] != (buffer, index)
                or draw.fields[1:4] != (seal.fields[1], handle, digest)
                or draw.fields[5] != epoch or draw.word(6) != 1 or draw.word(7) != 1):
            reasons["replayed child, parent, or executed draw count differed"] += 1
            continue
        selected[selector]["exact_replayed_leaf"] += 1
        selected[selector][pipeline_key(draw, pipeline)] += 1

    def per_frame_counters():
        labels = ("lists_ended", "logical_commands", "guest_calls", "unknown_command_buffer_records",
                  "physical_commands", "diagnostic_suppressed", "recorded_leaf_definitions")
        for key, after in sorted(counter_rows.items()):
            if (before := counter_rows.get(key - 1)) is not None:
                yield key, dict(zip(labels, (a - b for a, b in zip(after, before))))

    return dict(
        frame=frame,
        accepted_by_selector=accepted,
        controls=controls,
        base_0_resources=[dict(address=address, attempts=count, identity=identity[address])
                          for address, count in resources.items()],
        base_0_child_shapes=[dict(selector=s, shape=shape, count=count)
                             for (s, shape), count in shapes.most_common()],
        base_0_by_selector={s: {**{k: v for k, v in counts.items() if isinstance(k, str)},
                                "pipelines": [dict(state=key, count=count) for key, count in counts.most_common()
                                              if not isinstance(key, str)]}
                            for s, counts in sorted(selected.items())},
        capture_exclusions=reasons,
        diagnostic_guards=[
            dict(leaf=key[0], program=key[1], main_target=key[2], depth_test_only=key[3], eligible=key[4],
                 count=count) for key, count in guards.most_common()
        ],
        diagnostic_bound_state=[dict(program=k[0], color=k[1], depth=k[2], count=v)
                                for k, v in cut_state.most_common()],
        stock_frame_counter_deltas=dict(per_frame_counters()),
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("case", type=Path)
    args = parser.parse_args()
    capture = read_capture(args.case / "scene.raw")
    identity = json.loads((args.case / "scene.raw.identity.json").read_text(encoding="utf-8"))
    report = summarize(capture, identity, expected_mesh())
    out = args.case / "probe-summary.json"
    out.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(out)


if __name__ == "__main__":
    main()
