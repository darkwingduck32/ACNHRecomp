"""Verify ordered upstream depth catalog markers, fallback, and D32 readbacks."""
import argparse
from collections import defaultdict
import json
from pathlib import Path

import numpy as np
from PIL import Image, ImageFilter

from depth_meshes import MESHES
from verify import accounting, expected_coverage, read_capture
from verify_depth import read_depth
from verify_world import validate_live_parameters


def capture_depth(case, slot):
    start = 0xD2000000 + 2 * slot
    return tuple(read_depth(case / f"frames/00000_{tag:x}.raw", 1280, 720) for tag in (start, start + 1))


def depth_comparison(before, after, other_before, other_after):
    same_input = before == other_before
    a = before != after
    b = other_before != other_after
    both = a & b & same_input
    ulps = np.abs(after[both].view(np.uint32).astype(np.int64) - other_after[both].view(np.uint32).astype(np.int64))
    return dict(stock_only_matching_prior=int(np.count_nonzero(b & ~a & same_input)),
                native_only_matching_prior=int(np.count_nonzero(a & ~b & same_input)),
                shared_matching_prior=int(both.sum()), depth_ulp_p95=float(np.quantile(ulps, .95)) if ulps.size else None,
                depth_ulp_max=int(ulps.max()) if ulps.size else None)


def measure(case, stock_shape_join, forced, fallback=None):
    capture = read_capture(case / "scene.raw")
    validate_live_parameters(capture)
    frame = capture.frame

    def at(kind, stamp=frame):
        return [row for row in capture.rows if row.kind == kind and row.frame == stamp]

    spans = sorted(at(15, frame + 1), key=lambda row: row.fields[3])
    if len(spans) != len(MESHES) or {r.word(24) for r in spans} != set(range(len(MESHES))):
        raise ValueError("Expected exactly one native catalog marker per verified mesh")
    if any(row.subtype != (7 if forced else 0) or not row.word(21) or not row.word(23) for row in spans):
        raise ValueError("A catalog marker executed a different replay path")
    if len({row.fields[1] for row in spans}) != 1 or len({row.fields[3] for row in spans}) != len(MESHES):
        raise ValueError("Catalog spans are not independently ordered in the same pass")

    stock_spans = json.loads(stock_shape_join.read_text(encoding="utf-8"))["live_candidate_spans"]
    expected_groups = {entry[:3] for entry in MESHES}
    stock_order = [tuple(span["identity"][3:]) for span in stock_spans if tuple(span["identity"][3:]) in expected_groups]
    if [MESHES[row.word(24)][:3] for row in spans] != stock_order:
        raise ValueError("Catalog replay reordered the stock mesh spans")

    sealed = defaultdict(list)
    for row in at(12):
        if row.subtype == 1:
            parent, marker_index = row.fields[1], row.fields[3]
            sealed[parent, marker_index].append(row.fields[0])
    direct = {row.fields[0]: row for row in at(59)}
    if len(direct) != sum(entry[3] for entry in MESHES):
        raise ValueError("Unexpected direct upstream pair count")
    attempts = {row.fields[0]: row for row in at(8) if row.subtype == 2}
    stock_calls = at(60)
    stock_binds = at(58)
    stock_sequences = {row.fields[0] for row in stock_calls}
    if (stock_sequences & direct.keys() or set(attempts) != stock_sequences | direct.keys() or
            len(stock_binds) != len(stock_calls) or len(stock_calls) != len(stock_sequences)):
        raise ValueError("The original HLE stream does not account for exactly the non-native pairs")
    for bind, call in zip(stock_binds, stock_calls):
        attempt = attempts[call.fields[0]]
        if (bind.fields[:4] != call.fields[1:5] or (bind.word(3) | bind.word(4) << 32) != attempt.fields[3]):
            raise ValueError("A surviving stock bind does not precede its original stock call")

    stats = accounting(capture.rows, frame, spans[0])
    if (stats["guest_attempts"] != 4360 or stats["unknown_records"] or
            stats["physical_native_markers"] != len(MESHES) or stats["compact_members"] != len(direct)):
        raise ValueError("Unexpected logical, physical or replay accounting")
    uniform_replay = at(61, frame + 1)
    fallback_draws = {row.subtype: row for row in at(63, frame + 1)}
    expected_uniforms = []
    depth_results = []
    for span in spans:
        slot = span.word(24)
        geometry = MESHES[slot][:3]
        first, parent, _, start, end, count = span.fields
        sequences = sealed[(parent, start)]
        if count != MESHES[slot][3] or len(sequences) != count or first != sequences[0] or start != end:
            raise ValueError(f"{geometry} does not contain the exact original members")
        if any(sequence not in direct or direct[sequence].subtype != slot for sequence in sequences):
            raise ValueError(f"{geometry} marker changed the verified mesh identity")
        indices = range(count) if forced else (count - 1,)
        for index in indices:
            action = direct[sequences[index]]
            address = action.fields[5]
            expected_uniforms.append((action.fields[0], parent, index, address, address, 192))
        if forced:
            recorded = fallback_draws.get(slot)
            if recorded is None or recorded.fields[:5] != (first, parent, count, 1, 1):
                raise ValueError(f"{geometry} fallback lacks complete D32 readbacks")
        elif (span.word(6), span.word(7), span.word(9), span.word(22)) != (97, 126, 1, 3):
            raise ValueError(f"{geometry} native depth replay lacks its pinned pipeline or readbacks")

        before, after = capture_depth(case, slot)
        coverage = expected_coverage(capture.rows, frame, parent, start, end, count, drum=True, geometry=geometry)
        changed = before != after
        outside = changed & (np.asarray(coverage.filter(ImageFilter.MaxFilter(5))) == 0)
        entry = dict(archive=geometry[0], model=geometry[1], shape=geometry[2], instances=count,
                     changed_depth_pixels=int(changed.sum()), farther_depth_pixels=int(np.count_nonzero(after > before)),
                     changed_outside_owned_coverage=int(outside.sum()))
        if entry["farther_depth_pixels"] or entry["changed_outside_owned_coverage"]:
            raise ValueError(f"{geometry} changed D32 outside the proved coverage or depth direction: {entry}")
        Image.fromarray(changed).save(case / f"depth-mask-{slot}.png")
        if fallback:
            entry["comparison"] = depth_comparison(before, after, *capture_depth(fallback, slot))
        depth_results.append(entry)
    if ([row.fields for row in uniform_replay] != expected_uniforms or
            any(row.subtype != int(not forced) for row in uniform_replay)):
        raise ValueError("A catalog marker lost or reordered the required vertex-bank binding")
    if not any(row["changed_depth_pixels"] for row in depth_results[1:]):
        raise ValueError("No additional mesh wrote D32")
    return dict(frame=frame, fallback=forced, direct_pairs=len(direct), avoided_hle_entries=2 * len(direct),
                remaining_selector2_bind_hle_entries=len(stock_binds), remaining_selector2_call_hle_entries=len(stock_calls),
                stock_uniforms_applied=len(uniform_replay), observed_meshes=depth_results, **stats)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("case", type=Path)
    parser.add_argument("stock_shape_join", type=Path)
    parser.add_argument("--forced-fallback", action="store_true")
    parser.add_argument("--compare-fallback", type=Path)
    args = parser.parse_args()
    if args.forced_fallback and args.compare_fallback:
        parser.error("Depth comparison expects a native case and a separate forced-fallback case")
    report = measure(args.case, args.stock_shape_join, args.forced_fallback, args.compare_fallback)
    (args.case / "selector2-catalog-report.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(report))


if __name__ == "__main__":
    main()
