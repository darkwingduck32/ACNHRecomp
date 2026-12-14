"""Run the feedback observer on a fresh copy of the local benchmark save."""
import argparse
import configparser
from datetime import datetime
from math import isfinite
from pathlib import Path
import subprocess
import sys
import time

from overlay import PRIVATE, verify_game


sys.path.insert(0, str(PRIVATE / "perf-dec10"))
import run_game


def run(player, output, first, last, walk_before, timeout, *, writeback_digest=False):
    verify_game(run_game.SOURCE)
    save_before = run_game.save_manifest(run_game.FIXTURE)
    clock = int(datetime.fromisoformat("2026-11-22T10:00:00").timestamp())
    env = run_game.create_run(output, clock, False, first - walk_before if walk_before else last + 1, last + 1, 1500)
    path = output / "config.ini"
    config = configparser.ConfigParser()
    config.read(path)
    config["video"].update(mode="handheld", resolution="native", upscaler="fsr", temporal="off", frame_gen="off")
    with path.open("w") as stream:
        config.write(stream)
    env.update(NX_NATIVE_FEEDBACK_FIRST=str(first), NX_NATIVE_FEEDBACK_LAST=str(last),
               NX_GAME_FRAME_PACING="1", NX_PARALLEL_REPLAY="0", NX_REPLAY_THREAD="0", NX_VK_DEFER="0")
    if writeback_digest:
        env["NX_NATIVE_FEEDBACK_WRITEBACK_DIGEST"] = "1"
    with (output / "stdout.log").open("wb") as stream:
        process = subprocess.Popen([str(player)], cwd=output, env=env, stdin=subprocess.DEVNULL,
                                   stdout=stream, stderr=subprocess.STDOUT)
        try:
            deadline = time.monotonic() + timeout
            while time.monotonic() < deadline:
                if process.poll() is not None:
                    raise RuntimeError(f"Feedback player exited ({process.returncode})")
                if run_game.trace_count(output / "presents.bin") >= last + 6:
                    return
                time.sleep(.2)
            raise TimeoutError(f"Feedback player did not complete frame window {first}–{last}")
        finally:
            if process.poll() is None:
                process.terminate()
                process.wait(timeout=10)
            if run_game.save_manifest(run_game.FIXTURE) != save_before:
                raise RuntimeError("Source save changed during feedback capture")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    probe = PRIVATE / "native-render-feedback"
    parser.add_argument("--player", type=Path, default=probe / "player/native-feedback.exe")
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--first", type=int, default=1374)
    parser.add_argument("--last", type=int, default=1385)
    parser.add_argument("--walk-before", type=int, default=16)
    parser.add_argument("--timeout", type=float, default=150)
    parser.add_argument("--writeback-digest", action="store_true", help="Hash offsets and bytes copied by compute writebacks")
    args = parser.parse_args()
    output = args.output.resolve()
    player = args.player.resolve()
    if not output.is_relative_to(probe) or output.exists():
        parser.error("output must be a new directory under private/native-render-feedback")
    if not player.is_relative_to(probe) or not player.is_file():
        parser.error("player must be an existing file under private/native-render-feedback")
    if not (0 <= args.last - args.first < 120 and 0 <= args.walk_before <= args.first):
        parser.error("enter a valid frame window of up to 120 frames")
    if not isfinite(args.timeout) or args.timeout <= 0:
        parser.error("timeout must be finite and positive")
    run(player, output, args.first, args.last, args.walk_before, args.timeout, writeback_digest=args.writeback_digest)


if __name__ == "__main__":
    main()
