"""Run the separate native-present terrain trim proof on a local copied save."""
import argparse
from datetime import datetime
import json
from math import isfinite
from pathlib import Path
import sys
from contextlib import nullcontext
from unittest.mock import patch

from overlay import ROOT, verify_game
from present_overlay import covered_color_shapes
from verify_color_shapes import audit, uncovered_stock
from verify_present_trim import OUTCOMES, measure, measure_live

sys.path.insert(0, str(ROOT))
from tools.native_scene.feedback.compare import resource_paths, retirements
from tools.native_scene.feedback.report import read_events
from tools.native_scene.presentation_capture import run as present
from tools.native_scene.capture import Capture


def held_reconstruction(capture, *args, **kwargs):
    layers = [index for index, row in enumerate(capture.rows) if row.frame == capture.frame and row.kind == 7]
    if len(layers) != 1:
        raise ValueError('Expected exactly one current terrain pass in the held capture')
    filtered = Capture(capture.frame, tuple(row for index, row in enumerate(capture.rows)
                                            if row.frame != capture.frame or row.kind != 2 or index >= layers[0]))
    return original_reconstruction(filtered, *args, **kwargs)


original_reconstruction = present.reconstruct_terrain


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("case", "player", "dll", "renderer", "assets"):
        parser.add_argument(f"--{name}", required=True, type=Path)
    parser.add_argument("--frame", type=int, default=1380)
    parser.add_argument("--walk-before", type=int, default=18)
    parser.add_argument("--timeout", type=float, default=150)
    parser.add_argument("--mode", choices=OUTCOMES, default="trim")
    parser.add_argument("--feedback", action="store_true", help="Trace graphics and compute feedback for the composed capture")
    parser.add_argument("--shape-preflight", action="store_true", help="Trace additional stock color geometry with no color omission")
    parser.add_argument("--color-witness", type=Path, help="Enable the additional color shapes certified by this copied-save case")
    parser.add_argument("--depth-proof", action="store_true", help="Exercise the seven held D32 spans with the prepared native color")
    parser.add_argument("--live-only", action="store_true", help="Exercise bounded native presentation without raw capture files")
    parser.add_argument("--frames", type=int, help="Number of live-only sources beginning at --frame")
    parser.add_argument("--resident", action="store_true", help="Use the composed native resident assets")
    parser.add_argument("--river", action="store_true", help="Include ordinary river tiles from the composed resident catalog")
    parser.add_argument("--oak-canopy", type=Path, help="Include registered oaks from the composed resident catalog")
    parser.add_argument("--grass", action="store_true", help="Use the native season-dependent Base_0 material")
    parser.add_argument("--grass-shapes", action="store_true", help="Use the atlas on the additional certified terrain meshes")
    parser.add_argument("--shoreline", action="store_true", help="Include the copied fixture's shoreline and ocean")
    parser.add_argument("--yaw", type=float, default=0)
    parser.add_argument("--pitch", type=float, default=0)
    parser.add_argument("--zoom", type=float, default=1)
    parser.add_argument("--clock", type=datetime.fromisoformat, help="ISO date and time for the copied fixture")
    parser.add_argument("--measure-prepare", action="store_true", help="Capture native preparation timings")
    parser.add_argument("--background", action="store_true", help="Prepare the next native image after the previous present")
    parser.add_argument("--untiler", type=Path, help="Texture untiler for the independent resident comparison")
    args = parser.parse_args()
    private = ROOT / "private"
    case = args.case.resolve()
    paths = [getattr(args, name).resolve() for name in ("player", "dll", "renderer", "assets")]
    if case.exists() or not case.is_relative_to(private):
        parser.error("Choose a new case directory under private/")
    if any(not path.is_file() or not path.is_relative_to(private) for path in paths):
        parser.error("Player, DLL, renderer and assets must be private files")
    if args.frame < 3 or not 0 <= args.walk_before < args.frame or not isfinite(args.timeout) or args.timeout <= 0:
        parser.error("Choose a valid frame, walk lead and positive timeout")
    if args.shape_preflight and args.mode != "forced-stock":
        parser.error("Shape preflight requires --mode forced-stock")
    if args.color_witness and (args.shape_preflight or not args.color_witness.resolve().is_relative_to(private)):
        parser.error("Use the private color witness for the separate widened test")
    if args.live_only and (args.frames is None or args.frames < 1 or
                           args.frame + args.frames - 1 > present.reference.MAX_LIVE_FRAME_ID or
                           args.mode == "late" or args.feedback or args.shape_preflight):
        parser.error("Live-only requires a bounded early trim or forced-stock frame window")
    if not args.live_only and args.frames is not None:
        parser.error("Use --live-only with --frames")
    if args.resident and not args.live_only and (args.untiler is None or not args.untiler.is_file()):
        parser.error("Provide the texture untiler for the independent resident comparison")
    if (args.river or args.oak_canopy or args.grass or args.grass_shapes or args.shoreline) and not args.resident:
        parser.error("Use --resident with the composed scene assets")
    if args.oak_canopy and (not args.oak_canopy.is_file() or not args.oak_canopy.resolve().is_relative_to(private)):
        parser.error("Provide the private oak canopy archive used by the catalog")
    if args.depth_proof and (args.live_only or args.walk_before or args.shape_preflight or args.mode == 'late'):
        parser.error("The composed depth proof requires a held early capture with --walk-before 0")
    if not all(map(isfinite, (args.yaw, args.pitch, args.zoom))) or args.zoom <= 0:
        parser.error("Choose finite camera angles and a positive zoom")
    if args.background and args.mode == 'late':
        parser.error("Background preparation requires an early trim or forced-stock mode")

    import run_game

    verify_game(run_game.SOURCE)
    signatures = covered_color_shapes(args.color_witness, run_game.SOURCE / "romfs") if args.color_witness else []
    shape_names = ["FldUnit/Base_0", *("/".join(entry[:3]) for entry in signatures)] if signatures else []
    original = run_game.create_run

    def setup(*values):
        env = original(*values)
        for key in ("NX_NATIVE_SCENE_PRESENT_EARLY", "NX_NATIVE_TERRAIN_PRESENT_TRIM_FORCE_STOCK",
                    "NX_NATIVE_TERRAIN_TRACE_PRESENT_SHAPES", "NX_NATIVE_TERRAIN_PRESENT_TRIM_SHAPES",
                    "NX_NATIVE_TERRAIN_PRESENT_TRIM_LIVE", "NX_NATIVE_TERRAIN_PRESENT_DEPTH_PROOF",
                    "NX_NATIVE_TERRAIN_HYBRID", "NX_NATIVE_TERRAIN_HYBRID_COMPACT",
                    "NX_NATIVE_TERRAIN_CUT_SELECTOR0"):
            env.pop(key, None)
        env.update(NX_NATIVE_TERRAIN_BYPASS_OBSERVE="1", NX_NATIVE_TERRAIN_PRESENT_TRIM="1",
                   NX_NATIVE_SCENE_LIVE_PRODUCERS="1", NX_PARALLEL_PLAN="0", NX_PARALLEL_REPLAY="0",
                   NX_REPLAY_THREAD="0", NX_VISIBLE_GROUP="0", NX_TERRAIN_REJECT_MODE="0",
                   NX_SWAP_FS="0", NX_SKIP_FS="0")
        if args.mode == "forced-stock":
            env["NX_NATIVE_TERRAIN_PRESENT_TRIM_FORCE_STOCK"] = "1"
        if args.shape_preflight:
            env["NX_NATIVE_TERRAIN_TRACE_PRESENT_SHAPES"] = "1"
        if signatures:
            env["NX_NATIVE_TERRAIN_PRESENT_TRIM_SHAPES"] = "1"
        if args.depth_proof:
            env.update(NX_NATIVE_TERRAIN_PRESENT_DEPTH_PROOF="1", NX_NATIVE_TERRAIN_HYBRID="1",
                       NX_NATIVE_TERRAIN_HYBRID_COMPACT="1", NX_NATIVE_TERRAIN_HYBRID_DEPTH="1",
                       NX_NATIVE_TERRAIN_HYBRID_DEPTH_DRUM="1", NX_NATIVE_TERRAIN_UPSTREAM_DEPTH="1",
                       NX_NATIVE_TERRAIN_UPSTREAM_CATALOG="1", NX_NATIVE_TERRAIN_HYBRID_SNAPSHOT="1")
            if args.mode == 'forced-stock':
                env["NX_NATIVE_TERRAIN_HYBRID_FORCE_FALLBACK"] = "1"
        if args.live_only:
            env.pop("NX_NATIVE_TERRAIN_CAPTURE", None)
            env["NX_NATIVE_TERRAIN_PRESENT_TRIM_LIVE"] = "1"
        if args.feedback:
            env.update(NX_NATIVE_FEEDBACK_FIRST=str(args.frame - 1), NX_NATIVE_FEEDBACK_LAST=str(args.frame + 5),
                       NX_NATIVE_FEEDBACK_WRITEBACK_DIGEST="1")
        return env

    reconstruction = patch.object(present, 'reconstruct_terrain', held_reconstruction) if args.depth_proof else nullcontext()
    with patch.object(run_game, "create_run", setup), reconstruction:
        present.run(case, *paths, args.frame, args.walk_before, args.timeout,
                    audit_submits=not args.live_only, early=args.mode != "late", resident=args.resident,
                    untiler=args.untiler, live_only=args.live_only, count=args.frames, river=args.river,
                    oak_canopy=args.oak_canopy, grass=args.grass, grass_shapes=args.grass_shapes, shoreline=args.shoreline,
                    yaw=args.yaw, pitch=args.pitch, zoom=args.zoom,
                    clock_at=None if args.clock is None else int(args.clock.timestamp()),
                    measure_prepare=args.measure_prepare, background=args.background)
    depth = None
    omitted_depth = frozenset()
    if args.depth_proof:
        from verify_present_depth import measure as measure_depth

        depth, omitted_depth = measure_depth(case, args.mode == 'forced-stock', game=run_game.SOURCE)
        (case / "present-depth.json").write_text(json.dumps(depth, indent=2) + "\n", encoding="utf-8")
    report = (measure_live(case, args.mode, args.frame, args.frames, shape_names) if args.live_only
              else measure(case, args.mode, omitted_depth))
    if depth is not None:
        report["held_depth"] = depth
    if signatures and not args.live_only:
        scoped = report["shape_slots_by_replay_frame"]
        expected_slots = set(range(len(signatures) + 1))
        seen = [set().union(*scoped.values())] if args.depth_proof else [set(slots) for slots in scoped.values()]
        if any(slots != expected_slots for slots in seen):
            raise ValueError("The widened cut did not cover Base_0 and each of the ten certified color shapes")
        report["color_shapes_by_replay_frame"] = {frame: {shape_names[slot]: count for slot, count in slots.items()}
                                                  for frame, slots in scoped.items()}
        report["uncovered_stock_shapes_by_replay_frame"] = uncovered_stock(case, args.color_witness,
                                                                           run_game.SOURCE / "romfs",
                                                                           allow_catalog_fallback=args.depth_proof)
    if args.feedback:
        with (case / "stdout.log").open(encoding="utf-8", errors="replace") as log:
            events = sorted(read_events(log), key=lambda row: row.ns)
        ranges = retirements(events, args.frame, args.frame + 2)
        paths, graph_limits = resource_paths(events, args.frame, args.frame + 2)
        report["feedback"] = dict(writeback_ranges=sum(sum(values.values()) for values in ranges.values()),
                                  path_counts={name: sum(counts.values()) for name, counts in paths.items()},
                                  graphics_read_limits=graph_limits)
    (case / "present-trim.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(report))
    if args.shape_preflight:
        shapes = audit(case, run_game.SOURCE / "romfs", require_live=True)
        (case / "selector0-shape-joins.json").write_text(json.dumps(shapes, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
