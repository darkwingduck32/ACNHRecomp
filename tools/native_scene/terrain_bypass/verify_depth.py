"""Verify the recorded selector-2 state and D32 output in the stock depth observation."""
import argparse
import json
from pathlib import Path
import struct

import numpy as np
from PIL import Image, ImageFilter

from verify import accounting, expected_coverage
from verify_world import validate_live_parameters
from tools.native_scene.capture import read_capture


def read_depth(path, width, height):
    data = path.read_bytes()
    if len(data) != 12 + width * height * 4 or struct.unpack_from("<3I", data) != (width, height, 126):
        raise ValueError(f"Unexpected D32 dump {path}")
    depth = np.frombuffer(data, dtype="<f4", offset=12).reshape(height, width)
    if not np.all(np.isfinite(depth)) or float(depth.min()) < 0 or float(depth.max()) > 1:
        raise ValueError(f"Invalid transferred depth range in {path}")
    return depth


def measure(case, authored_capture=None):
    capture = read_capture(authored_capture or case / "scene.raw")
    starts = [r for r in capture.rows if r.kind == 17 and r.subtype == 2]
    ends = [r for r in capture.rows if r.kind == 18 and r.subtype == 2]
    if len(starts) != 1 or len(ends) != 1:
        raise ValueError(f"Expected one complete selector-2 replay span, found {len(starts)} starts and {len(ends)} ends")
    state, = starts
    end, = ends
    if end.fields[:2] != state.fields[:2] or state.frame != end.frame or state.frame != capture.frame + 1:
        raise ValueError("The states do not identify the same replay span")
    _, parent, attempts, draws, made_before, made_after = end.fields
    if not made_before or not made_after or attempts != draws or draws != state.word(0):
        raise ValueError("The stock depth span did not execute fully between D32 snapshots")
    width, height = state.word(15), state.word(16)
    before = read_depth(case / "frames/00000_d2000000.raw", width, height)
    after = read_depth(case / "frames/00000_d2000001.raw", width, height)
    coverage = expected_coverage(capture.rows, capture.frame, parent, end.word(0), end.word(1), attempts,
                                 drum=authored_capture is not None)
    changed = after != before
    outside = changed & (np.asarray(coverage.filter(ImageFilter.MaxFilter(5))) == 0)
    Image.fromarray(changed).save(case / "stock-depth-mask.png")
    coverage.save(case / "depth-owned-coverage.png")
    report = dict(
        recording_frame=capture.frame,
        replay_frame=state.frame,
        stock_draws=draws,
        program={"vertex": "f6b2598606445ade", "fragment": "9defa7b050d05f3b"},
        depth_test=bool(state.word(3) & 1),
        depth_write=bool(state.word(3) & 2),
        stencil_test=bool(state.word(3) & 4),
        depth_nvn_compare=state.word(1),
        depth_vk_compare=state.word(2),
        depth_bias_enable=bool(state.word(9)),
        depth_bias=state.floats(10, 3),
        color_mask=state.word(4),
        color_blend_enable=bool(state.word(29)),
        cull_mode=state.word(5),
        front_face=state.word(6),
        polygon_mode=state.word(7),
        polygon_offset_enable_mask=state.word(8),
        color_vk_format=state.word(13),
        depth_vk_format=state.word(14),
        target_size=[width, height],
        depth_sample_field=state.word(17),
        color_view_mip_layer=state.word(18),
        depth_view_mip_layer=state.word(19),
        viewport=[state.word(i) for i in range(20, 24)],
        scissor=[state.word(i) for i in range(24, 28)],
        depth_range=state.floats(30, 2),
        open_before_snapshot=bool(state.word(28)),
        targets=[hex(v) for v in state.fields[2:4]],
        vk_views=[hex(v) for v in state.fields[4:6]],
        changed_depth_pixels=int(changed.sum()),
        closer_depth_pixels=int(np.count_nonzero(after < before)),
        farther_depth_pixels=int(np.count_nonzero(after > before)),
        owned_coverage_pixels=int(np.count_nonzero(coverage)),
        changed_outside_owned_coverage=int(outside.sum()),
        changed_depth_range=[float(after[changed].min()), float(after[changed].max())] if changed.any() else [],
    )
    if report["color_mask"]:
        a = np.asarray(Image.open(case / "frames/00000_d2000010.ppm").convert("RGB"))
        b = np.asarray(Image.open(case / "frames/00000_d2000011.ppm").convert("RGB"))
        report["changed_color_pixels"] = int(np.count_nonzero(np.any(a != b, axis=2)))
    return report


def measure_native(case, stock_case=None, authored_capture=None):
    capture = read_capture(case / "scene.raw")
    spans = [r for r in capture.rows if r.kind == 15 and r.word(21)]
    if len(spans) != 1:
        raise ValueError(f"Expected one native selector-2 replay span, found {len(spans)}")
    span, = spans
    if span.subtype != 0 or span.word(22) != 3 or span.word(6) != 97 or span.word(7) != 126 or span.word(9) != 1:
        raise ValueError(f"Native depth branch did not issue with the proven pipeline and both snapshots ({span.subtype})")
    _, parent, _, start, end, count = span.fields
    drum = bool(span.word(23))
    live = validate_live_parameters(capture) if drum else None
    report = accounting(capture.rows, capture.frame, span)
    width, height = span.word(13), span.word(14)
    before = read_depth(case / "frames/00000_d2000000.raw", width, height)
    after = read_depth(case / "frames/00000_d2000001.raw", width, height)
    coverage = expected_coverage(capture.rows, capture.frame, parent, start, end, count, drum=drum)
    changed = before != after
    outside = changed & (np.asarray(coverage.filter(ImageFilter.MaxFilter(5))) == 0)
    coverage.save(case / "depth-owned-coverage.png")
    Image.fromarray(changed).save(case / "native-depth-mask.png")
    native = dict(
        recording_frame=capture.frame, replay_frame=span.frame, authored_deformation=drum,
        owned_draws=1, owned_instances=count,
        changed_depth_pixels=int(changed.sum()), farther_depth_pixels=int(np.count_nonzero(after > before)),
        owned_coverage_pixels=int(np.count_nonzero(coverage)),
        changed_outside_owned_coverage=int(outside.sum()),
        changed_depth_range=[float(after[changed].min()), float(after[changed].max())] if changed.any() else [],
        **report,
    )
    if stock_case:
        if drum:
            stock = read_capture(authored_capture or stock_case / "scene.raw")
            stock_parameters = {r.words[:32] for r in stock.rows if r.kind == 50 and r.frame == stock.frame}
            if stock_parameters != {live.words[:32]}:
                raise ValueError("The live and stock-side scene captures have different authored settings")
            span_end, = [r for r in stock.rows if r.kind == 18 and r.subtype == 2]
            stock_expected = expected_coverage(stock.rows, stock.frame, span_end.fields[1], span_end.word(0),
                                               span_end.word(1), span_end.fields[2], drum=True)
        else:
            stock_expected = Image.open(stock_case / "depth-owned-coverage.png")
        if not np.array_equal(stock_expected, np.asarray(coverage)):
            raise ValueError("The native and stock runs have different captured terrain geometry or camera coverage")
        stock_before = read_depth(stock_case / "frames/00000_d2000000.raw", width, height)
        stock_after = read_depth(stock_case / "frames/00000_d2000001.raw", width, height)
        stock_changed = stock_before != stock_after
        both = changed & stock_changed
        same_prior_depth = before == stock_before
        shared_same_input = both & same_prior_depth
        ulps = np.abs(after[shared_same_input].view(np.uint32).astype(np.int64)
                      - stock_after[shared_same_input].view(np.uint32).astype(np.int64))
        native["compared_to_stock"] = dict(
            stock_only_pixels=int(np.count_nonzero(stock_changed & ~changed)),
            native_only_pixels=int(np.count_nonzero(changed & ~stock_changed)),
            stock_only_pixels_with_matching_prior_depth=int(np.count_nonzero(stock_changed & ~changed & same_prior_depth)),
            native_only_pixels_with_matching_prior_depth=int(np.count_nonzero(changed & ~stock_changed & same_prior_depth)),
            shared_changed_pixels=int(both.sum()),
            shared_changed_pixels_with_matching_prior_depth=int(shared_same_input.sum()),
            equal_final_depth_on_shared_matching_prior=int(np.count_nonzero(ulps == 0)),
            depth_ulp_p50=float(np.quantile(ulps, 0.5)) if ulps.size else None,
            depth_ulp_p95=float(np.quantile(ulps, 0.95)) if ulps.size else None,
            depth_ulp_p99=float(np.quantile(ulps, 0.99)) if ulps.size else None,
            depth_ulp_max=int(ulps.max()) if ulps.size else None,
        )
    if live:
        native.update(live_wave_offset=hex(live.fields[3]), live_parameter_bits=[hex(live.word(i)) for i in range(8)])
    return native


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("case", type=Path)
    parser.add_argument("--native", action="store_true")
    parser.add_argument("--compare-stock", type=Path)
    parser.add_argument("--stock-authored-capture", type=Path)
    args = parser.parse_args()
    if args.compare_stock and not args.native:
        parser.error("--compare-stock requires --native")
    if args.native and args.stock_authored_capture and not args.compare_stock:
        parser.error("--stock-authored-capture requires --compare-stock in native mode")
    if args.native:
        report = measure_native(args.case, args.compare_stock, args.stock_authored_capture)
    else:
        report = measure(args.case, args.stock_authored_capture)
    (args.case / "selector2-depth-report.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(report))
    if not report["changed_depth_pixels"] or report["farther_depth_pixels"]:
        raise ValueError("The LESS depth test did not produce a closer depth mutation")
    if args.native and report["changed_outside_owned_coverage"]:
        raise ValueError("The native depth mutation escaped the owned terrain mask")


if __name__ == "__main__":
    main()
