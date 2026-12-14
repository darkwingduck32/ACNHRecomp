"""Capture one stock or native World AO frame using a fresh local save copy."""

from argparse import ArgumentParser
from pathlib import Path
from unittest.mock import patch

from ..reference_capture import run as reference


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--mode', choices=('stock', 'native', 'batch', 'fallback', 'record', 'record-fallback'), required=True)
    parser.add_argument('--player', type=Path, required=True)
    parser.add_argument('--case', type=Path, required=True)
    parser.add_argument('--frame', type=int, default=1380)
    parser.add_argument('--walk-before', type=int, default=16)
    parser.add_argument('--timeout', type=float, default=120)
    parser.add_argument('--gaussian-witness', action='store_true', help='Capture AGL sampler state and horizontal scratch')
    gaussian = parser.add_mutually_exclusive_group()
    gaussian.add_argument('--native-gaussian', action='store_true', help='Issue the guarded native Gaussian draws')
    gaussian.add_argument('--gaussian-oracle', action='store_true', help='Capture stock and native results for the same GPU inputs')
    gaussian.add_argument('--force-gaussian-stock', action='store_true', help='Exercise the stock fallback at both guarded draws')
    args = parser.parse_args()
    private = reference.ROOT / 'private'
    player, case = args.player.resolve(), args.case.resolve()
    if not player.is_relative_to(private) or not player.is_file():
        parser.error('choose an existing private overlay player')
    if not case.is_relative_to(private) or case == private or case.exists():
        parser.error('choose a new case directory under private/')
    if args.frame < 2 or args.walk_before < 0 or args.timeout <= 0:
        parser.error('expected frame >= 2, nonnegative walk lead, and a positive timeout')

    import run_game

    original = run_game.create_run

    def setup(*values):
        # The proof hook runs at ordinary draw issue, before the guest-selected primitive is emitted.
        env = original(*values)
        env.update(NX_NATIVE_WORLD_AO=args.mode, NX_DRAW_MERGE='0', NX_VISIBLE_GROUP='0')
        native_gaussian = args.native_gaussian or args.gaussian_oracle or args.force_gaussian_stock
        if args.gaussian_witness or native_gaussian:
            env['NX_NATIVE_WORLD_AO_GAUSSIAN_WITNESS'] = '1'
        if native_gaussian:
            env['NX_NATIVE_WORLD_AO_GAUSSIAN'] = '1'
        if args.gaussian_oracle:
            env['NX_NATIVE_WORLD_AO_GAUSSIAN_ORACLE'] = '1'
        if args.force_gaussian_stock:
            env['NX_NATIVE_WORLD_AO_GAUSSIAN_FORCE_STOCK'] = '1'
        return env

    with patch.object(run_game, 'create_run', setup):
        reference.run(case, player, args.frame, args.timeout, 0., 0., 1., walk_before=args.walk_before)


if __name__ == '__main__':
    main()
