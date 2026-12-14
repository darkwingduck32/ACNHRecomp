"""Join authored DrumMgr observations with separate stock shader input evidence."""
import argparse
import json
from pathlib import Path

import numpy as np

from authored_config import ROOT, wave_bytes
from verify import read_capture


TERRAIN_VIEW_CALLER = 0x7A8830
FOLLOW_CAMERA_VIEW_CALLER = 0x374B944


def validate_live_parameters(capture):
    frame = capture.frame
    complete = [r for r in capture.rows if r.kind == 50 and r.subtype == 0 and r.frame == frame]
    provenance = {r.fields[5]: r for r in capture.rows if r.kind == 56 and r.subtype == 1 and r.frame == frame}
    drum = {r.fields[0]: r.words[16:32] for r in capture.rows if r.kind == 51 and r.subtype == 1 and r.frame == frame}
    if not complete or len({r.words[:32] for r in complete}) != 1:
        raise ValueError("Expected one unambiguous live terrain parameter value")
    packaged = wave_bytes(ROOT / "private/game")
    for row in complete:
        scene, manager, caller, offset, sequence, _ = row.fields
        source = provenance.get(sequence)
        if offset != 0x504 or caller != 0x39052E0 or source is None:
            raise ValueError("Live terrain parameters lack the pinned scene provenance")
        if (source.fields[:5] != (scene, manager, caller, 0x1468B04, offset) or source.word(12) != 1 or
                row.words[:16] != source.words[:16] or row.words[:16] != packaged or
                row.words[16:32] != drum.get(manager)):
            raise ValueError("Live terrain parameter values differ from their authored inputs")
    return complete[0]


def matrix_comparison(author, reference):
    actual = np.asarray(reference)
    return [dict(max_abs_error=float(np.max(np.abs(np.asarray(values) - actual))),
                 components_equal=int(np.count_nonzero(np.asarray(values) == actual)))
            for values in sorted(author)]


def measure(case, require_live=False):
    capture = read_capture(case / "scene.raw")
    frame = capture.frame
    authored = [r for r in capture.rows if r.kind == 51 and r.frame == frame]
    reference, = [r for r in capture.rows if r.kind == 53 and r.frame == frame + 1]
    context, = [r for r in capture.rows if r.kind == 54 and r.frame == frame + 1]
    shape, = [r for r in capture.rows if r.kind == 55 and r.frame == frame + 1]
    if not authored or not any(r.subtype == 1 for r in authored) or not any(r.subtype == 0 for r in authored):
        raise ValueError("Missing the terrain-worker or terrain-pass DrumMgr observations")
    if context.fields[2:4] != reference.fields[2:4] or shape.fields[2:4] != reference.fields[2:4]:
        raise ValueError("The reference inputs came from different replay spans")
    binds = [r for r in capture.rows if r.kind == 52 and r.frame == frame and r.fields[1] == reference.fields[0]]
    if not binds:
        raise ValueError("The reference User0 GPU address did not match a captured vertex bind")
    views = {r.floats(0, 12) for r in capture.rows if r.kind == 3 and r.frame == frame
             and r.fields[2] == TERRAIN_VIEW_CALLER}
    follow_views = {r.floats(0, 12) for r in capture.rows if r.kind == 3 and r.frame == frame
                    and r.fields[2] == FOLLOW_CAMERA_VIEW_CALLER}
    projections = {r.floats(0, 16) for r in capture.rows if r.kind == 4 and r.frame == frame
                   and r.fields[2] == 0x3883AB0 and r.floats(17, 1)[0] == 100000
                   and abs(r.floats(22, 1)[0] - 16 / 9) < 1e-5}
    attempt, = [r for r in capture.rows if r.kind == 8 and r.frame == frame and r.fields[0] == shape.fields[3]]
    models = {r.floats(0, 12) for r in capture.rows if r.kind == 1 and r.frame == frame and
              r.fields[:2] == attempt.fields[1:3]}
    result = dict(
        frame=frame,
        authored_drum_only=[
            dict(site=hex(row.fields[2]), owner=hex(row.fields[0]), thread=row.fields[3],
                 drum=row.floats(4, 4), drum_bits=[hex(row.word(i)) for i in range(4, 8)],
                 matches_reference=all(row.word(i) == reference.word(i) for i in range(4, 8)))
            for row in authored
        ],
        reference_wave=reference.floats(0, 4),
        reference_drum=reference.floats(4, 4),
        reference_wave_bits=[hex(reference.word(i)) for i in range(4)],
        reference_drum_bits=[hex(reference.word(i)) for i in range(4, 8)],
        bind_sites=[
            dict(caller=hex(caller), saved_returns=[hex(v) for v in returns])
            for caller, returns in sorted({(r.fields[3], tuple(r.word(i) for i in range(5))) for r in binds})
        ],
        view_source=hex(TERRAIN_VIEW_CALLER),
        view_comparison=matrix_comparison(views, context.floats(0, 12)),
        follow_view_source=hex(FOLLOW_CAMERA_VIEW_CALLER),
        follow_view_comparison=matrix_comparison(follow_views, context.floats(0, 12)),
        projection_comparison=matrix_comparison(projections, context.floats(12, 16)),
        model_comparison=matrix_comparison(models, shape.floats(0, 12)),
    )
    if require_live:
        live = validate_live_parameters(capture)
        if live.words[:32] != reference.words[:32]:
            raise ValueError("Live terrain parameters and stock reference differ")
        result.update(live_wave_offset=hex(live.fields[3]), live_parameter_bits=[hex(live.word(i)) for i in range(8)])
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("case", type=Path)
    parser.add_argument("--require-live", action="store_true")
    args = parser.parse_args()
    report = measure(args.case, args.require_live)
    (args.case / "drum-world-report.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(report))
    if not all(r["matches_reference"] for r in report["authored_drum_only"]):
        raise ValueError("The authored DrumMgr fields and replay reference differ")
    for field, components in (("view_comparison", 12), ("projection_comparison", 16), ("model_comparison", 12)):
        if not any(row["components_equal"] == components for row in report[field]):
            raise ValueError(f"No exact authored match for {field}")


if __name__ == "__main__":
    main()
