"""Run the private observation player against a fresh local save copy."""
import argparse
from pathlib import Path
import sys
from unittest.mock import patch

from overlay import DEFAULT_OUTPUT, ROOT, verify_game

sys.path.insert(0, str(ROOT))
from tools.native_scene.reference_capture import run as reference


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("case")
    parser.add_argument("--frame", type=int, default=1380)
    parser.add_argument("--timeout", type=float, default=120)
    parser.add_argument("--player", type=Path, default=DEFAULT_OUTPUT / "player/native-terrain-probe.exe")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--diagnostic-cut-selector0", action="store_true")
    mode.add_argument("--hybrid", action="store_true")
    mode.add_argument("--hybrid-compact", action="store_true")
    mode.add_argument("--hybrid-compact-depth", action="store_true")
    mode.add_argument("--hybrid-compact-depth-drum", action="store_true")
    mode.add_argument("--observe-selector2-depth", action="store_true")
    parser.add_argument("--hybrid-snapshots", action="store_true")
    parser.add_argument("--force-hybrid-fallback", action="store_true")
    parser.add_argument("--trace-authored-world", action="store_true")
    parser.add_argument("--trace-upstream", action="store_true")
    parser.add_argument("--trace-upstream-shapes", action="store_true")
    parser.add_argument("--trace-early-draw", action="store_true")
    parser.add_argument("--upstream-depth", action="store_true")
    parser.add_argument("--upstream-depth-catalog", action="store_true")
    args = parser.parse_args()
    case_root = DEFAULT_OUTPUT / "runs"
    case = (case_root / args.case).resolve()
    if case.parent != case_root or case.exists():
        parser.error("Use a new case directory name without a path")
    player = args.player.resolve()
    if not player.is_relative_to(ROOT / "private") or not player.is_file():
        parser.error("--player must be an existing private overlay binary")
    if args.frame < 2 or args.timeout <= 0:
        parser.error("Use a frame of at least 2 and a positive timeout")
    depth = args.hybrid_compact_depth or args.hybrid_compact_depth_drum
    compact = args.hybrid_compact or depth
    hybrid = args.hybrid or compact
    if (args.hybrid_snapshots or args.force_hybrid_fallback) and not hybrid:
        parser.error("Hybrid snapshot and fallback options require a hybrid mode")
    if args.trace_authored_world and not args.observe_selector2_depth:
        parser.error("--trace-authored-world requires --observe-selector2-depth")
    if (args.trace_upstream or args.trace_upstream_shapes or args.trace_early_draw) and not args.observe_selector2_depth:
        parser.error("Upstream trace options require --observe-selector2-depth")
    if (args.upstream_depth or args.upstream_depth_catalog) and not args.hybrid_compact_depth_drum:
        parser.error("Upstream action requires --hybrid-compact-depth-drum")
    import run_game

    verify_game(run_game.SOURCE)
    case_root.mkdir(parents=True, exist_ok=True)

    create_original = run_game.create_run

    def create_run(*values):
        env = create_original(*values)
        env.update(NX_NATIVE_TERRAIN_BYPASS_OBSERVE="1", NX_PARALLEL_PLAN="0", NX_PARALLEL_REPLAY="0",
                   NX_REPLAY_THREAD="0", NX_VISIBLE_GROUP="0", NX_TERRAIN_REJECT_MODE="0",
                   NX_SWAP_FS="0", NX_SKIP_FS="0")
        if args.diagnostic_cut_selector0:
            env["NX_NATIVE_TERRAIN_CUT_SELECTOR0"] = "1"
        if hybrid:
            env["NX_NATIVE_TERRAIN_HYBRID"] = "1"
        if compact:
            env["NX_NATIVE_TERRAIN_HYBRID_COMPACT"] = "1"
        if depth:
            env["NX_NATIVE_TERRAIN_HYBRID_DEPTH"] = "1"
        if args.observe_selector2_depth:
            env["NX_NATIVE_TERRAIN_OBSERVE_DEPTH"] = "1"
        if args.hybrid_compact_depth_drum:
            env["NX_NATIVE_TERRAIN_HYBRID_DEPTH_DRUM"] = "1"
        if args.trace_authored_world or args.hybrid_compact_depth_drum:
            env["NX_NATIVE_TERRAIN_AUTHORED_WORLD"] = "1"
        if args.trace_upstream:
            env["NX_NATIVE_TERRAIN_TRACE_UPSTREAM"] = "1"
        if args.trace_upstream_shapes:
            env["NX_NATIVE_TERRAIN_TRACE_UPSTREAM_SHAPES"] = "1"
        if args.trace_early_draw:
            env["NX_NATIVE_TERRAIN_TRACE_EARLY_DRAW"] = "1"
        if args.upstream_depth or args.upstream_depth_catalog:
            env["NX_NATIVE_TERRAIN_UPSTREAM_DEPTH"] = "1"
        if args.upstream_depth_catalog:
            env["NX_NATIVE_TERRAIN_UPSTREAM_CATALOG"] = "1"
        if args.hybrid_snapshots:
            env["NX_NATIVE_TERRAIN_HYBRID_SNAPSHOT"] = "1"
        if args.force_hybrid_fallback:
            env["NX_NATIVE_TERRAIN_HYBRID_FORCE_FALLBACK"] = "1"
        return env

    with patch.object(run_game, "create_run", create_run):
        reference.run(case, player, args.frame, args.timeout, 0.0, 0.0, 1.0)


if __name__ == "__main__":
    main()
