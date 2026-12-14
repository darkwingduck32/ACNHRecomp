"""Run a render-suffix witness against a fresh local copy of the benchmark save."""
from argparse import ArgumentParser
from configparser import ConfigParser
from datetime import datetime
import json
from math import isfinite
from pathlib import Path
import subprocess
import sys
import time

from .overlay import PRIVATE
from .report import witness

sys.path.insert(0, str(PRIVATE / 'perf-dec10'))
import run_game


def run(player, case, first, last, walk_before, timeout, analyze=witness, bloom_splice=None):
    source_save = run_game.save_manifest(run_game.FIXTURE)
    clock = int(datetime.fromisoformat('2026-11-22T10:00:00').timestamp())
    walk_start = first + 2 - walk_before if walk_before else last + 1
    env = run_game.create_run(case, clock, False, walk_start, last + 1, 1500)
    config = ConfigParser()
    path = case / 'config.ini'
    config.read(path)
    config['video'].update(mode='handheld', resolution='native', upscaler='fsr', temporal='off', frame_gen='off')
    config['camera'].update(enabled='1', replace_models='1', reduce_fog='1', fov_degrees='31', reset_zoom_pct='100')
    with path.open('w') as stream:
        config.write(stream)
    env.update(NX_TERMINAL_FIRST=str(first), NX_TERMINAL_LAST=str(last), NX_VISIBLE_GROUP='0', NX_DRAW_MERGE='0',
               NX_GAME_FRAME_PACING='1', NX_PARALLEL_REPLAY='0', NX_REPLAY_THREAD='0', NX_VK_DEFER='0')
    for name in ('NX_NATIVE_BLOOM_MASK', 'NX_NATIVE_BLOOM_MASK_RAW', 'NX_NATIVE_BLOOM_MASK_FORCE_STOCK'):
        env.pop(name, None)
    if bloom_splice:
        (case / 'frames').mkdir()
        env.update(NX_NATIVE_BLOOM_MASK='1', NX_NATIVE_BLOOM_MASK_RAW='1', NX_SNAP_RAW='1')
        if bloom_splice == 'stock':
            env['NX_NATIVE_BLOOM_MASK_FORCE_STOCK'] = '1'
        if bloom_splice == 'sentinel':
            env.update(NX_NATIVE_BLOOM_MASK_SENTINEL='1', NX_NATIVE_BLOOM_MASK_STOCK_FRAME=str(first + 1))
    log = case / 'stdout.log'
    with log.open('wb') as stream:
        process = subprocess.Popen([str(player)], cwd=case, env=env, stdin=subprocess.DEVNULL,
                                   stdout=stream, stderr=subprocess.STDOUT)
        (case / 'player.pid').write_text(str(process.pid), encoding='ascii')
        try:
            deadline = time.monotonic() + timeout
            while time.monotonic() < deadline:
                if process.poll() is not None:
                    raise RuntimeError(f'Terminal witness player exited ({process.returncode})')
                if run_game.trace_count(case / 'presents.bin') >= last + 6:
                    break
                time.sleep(.2)
            else:
                raise TimeoutError(f'Terminal witness did not finish frames {first}–{last}')
        finally:
            if process.poll() is None:
                process.terminate()
                process.wait(timeout=10)
            if run_game.save_manifest(run_game.FIXTURE) != source_save:
                raise RuntimeError('Source save changed during terminal observation')
    with log.open(encoding='utf-8', errors='replace') as lines:
        return analyze(lines, range(first, last + 1))


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--player', required=True, type=Path)
    parser.add_argument('--case', required=True, type=Path)
    parser.add_argument('--first', default=1378, type=int)
    parser.add_argument('--last', default=1383, type=int)
    parser.add_argument('--walk-before', default=18, type=int)
    parser.add_argument('--timeout', default=110, type=float)
    parser.add_argument('--bloom-mask', action='store_true', help='Validate the bloom-mask witness instead')
    parser.add_argument('--bloom-splice', choices=('native', 'stock', 'sentinel'),
                        help='Test the opt-in bloom draw, force stock, or compare bright input in one run')
    args = parser.parse_args()
    case, player = args.case.resolve(), args.player.resolve()
    if not case.is_relative_to(PRIVATE) or case.exists() or not player.is_relative_to(PRIVATE) or not player.is_file():
        parser.error('Use an existing private player and a new private case directory')
    if not (2 <= args.first <= args.last < args.first + 16 and 0 <= args.walk_before <= args.first):
        parser.error('Use a positive witness window of up to 16 frames')
    if args.bloom_splice == 'sentinel' and args.last - args.first != 2:
        parser.error('Use exactly three frames for the native, stock, native sentinel sequence')
    if not isfinite(args.timeout) or args.timeout <= 0:
        parser.error('Use a finite positive timeout')
    try:
        analyze = witness
        if args.bloom_mask or args.bloom_splice:
            from .bloom_mask_report import witness as analyze
        report = run(player, case, args.first, args.last, args.walk_before, args.timeout, analyze, args.bloom_splice)
        if args.bloom_splice:
            from .verify_bloom_mask import verify_case
            report = verify_case(case, report, args.bloom_splice)
        print(json.dumps(report, indent=2))
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
