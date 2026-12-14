"""Capture three typed outdoor shadow source frames from a private copied save."""
from argparse import ArgumentParser
from pathlib import Path
from unittest.mock import patch

from ..reference_capture import run as reference
from .verify_feed import read_feed


def run(case, player, replay_frame, walk_before, timeout, *, raw_free):
    import run_game

    create = run_game.create_run
    first = replay_frame - 2
    sidecar = case / 'shadow-source.nst'

    def setup(*args):
        env = create(*args)
        env.update(NX_NATIVE_SHADOW_TYPED_FIRST=str(first), NX_NATIVE_SHADOW_TYPED_PATH=str(sidecar),
                   NX_SHADOWS='on', NX_DRAW_MERGE='0', NX_VISIBLE_GROUP='0',
                   NX_ASYNC_GPU='0', NX_PIPELINED='0', NX_PRESENT_THREAD='0')
        return env

    with patch.object(run_game, 'create_run', setup):
        reference.run(case, player, replay_frame, timeout, 24., 12., 1.2,
                      walk_before=walk_before, live_only=raw_free)
    try:
        with sidecar.open('rb') as source:
            frames = read_feed(source)
    except FileNotFoundError as error:
        raise ValueError('the typed sidecar was not published; inspect native-shadow diagnostics in stdout.log') from error
    if [frame.id for frame in frames] != list(range(first, first + 3)):
        raise ValueError('the typed sidecar published a different source range')
    if raw_free and ((case / 'scene.raw').exists() or any((case / 'frames').glob('*.ppm'))):
        raise ValueError('raw-free shadow source unexpectedly produced raw data or reference images')


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--case', required=True, type=Path)
    parser.add_argument('--player', required=True, type=Path)
    parser.add_argument('--frame', default=1381, type=int)
    parser.add_argument('--walk-before', default=18, type=int)
    parser.add_argument('--timeout', default=95, type=float)
    parser.add_argument('--raw-free', action='store_true')
    args = parser.parse_args()
    private = reference.ROOT / 'private'
    case, player = args.case.resolve(), args.player.resolve()
    if not case.is_relative_to(private) or case == private or case.exists():
        parser.error('choose a new case directory under private/')
    if not player.is_relative_to(private) or not player.is_file():
        parser.error('choose an existing private shadow overlay player')
    if args.frame < 4 or not 0 <= args.walk_before < args.frame or args.timeout <= 0:
        parser.error('choose an in-range source frame, nonnegative walk lead and positive timeout')
    try:
        run(case, player, args.frame, args.walk_before, args.timeout, raw_free=args.raw_free)
    except (OSError, ValueError, RuntimeError, TimeoutError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
