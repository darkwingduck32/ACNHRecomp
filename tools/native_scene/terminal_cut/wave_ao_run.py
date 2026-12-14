"""Run the existing AO/wave proof with the bounded headless terminal witness."""
from argparse import ArgumentParser, Namespace
from configparser import ConfigParser
import json
from pathlib import Path
from unittest.mock import patch

from ..water_capture import direct_channel_run as direct
from .headless_audit import audit


FRAME = 1380
FRAMES = 10


def terminal_settings(env, mode, record_terminal=False, retire_terminal=False):
    if env.pop('NX_SNAP_RAW', None) != '1':
        raise ValueError('expected the original AO/wave snapshot proof plan')
    env.update(NX_TERMINAL_FIRST='1380', NX_TERMINAL_LAST='1382',
               NX_TERMINAL_HEADLESS_CUT='1' if mode == 'native' else 'force-stock',
               NX_TERMINAL_CLOSED_INPUT='1',
               NX_NATIVE_FEEDBACK_FIRST='1379', NX_NATIVE_FEEDBACK_LAST='1385',
               NX_NATIVE_FEEDBACK_WRITEBACK_DIGEST='1', NX_LIVE='0', NX_FRAMEGEN='0')
    if record_terminal or retire_terminal:
        env['NX_TERMINAL_RECORD_MARKER'] = '1'
    if retire_terminal:
        env['NX_TERMINAL_RETIRE_REPLAY'] = '1'
    return env


def run(args):
    import run_game

    present = direct.present.run
    mode = args.mode

    def with_terminal(*values, **options):
        original = run_game.create_run

        def environment(*create_args):
            return terminal_settings(original(*create_args), mode, args.record_terminal, args.retire_terminal)

        with patch.object(run_game, 'create_run', environment):
            return present(*values, **options)

    options = Namespace(case=args.case, player=args.player, viewer=direct.VIEWER,
                        assets=direct.CATALOG, canopy=direct.CANOPY, validation=direct.VALIDATION,
                        frame=FRAME, frames=FRAMES, walk_before=16, timeout=120, grass_edge=False, clock=None,
                        ao='record' if mode == 'native' else 'record-fallback',
                        wave=mode, stock_case=args.stock_case)
    with patch.object(direct.present, 'run', with_terminal):
        proof = direct.run(options)

    case = args.case.resolve()
    channel = json.loads((case / 'native-channel.json').read_text(encoding='utf-8'))
    settings = ConfigParser()
    settings.read(case / 'config.ini', encoding='utf-8-sig')
    lines = (case / 'stdout.log').read_text(encoding='utf-8', errors='replace').splitlines()
    viewer = dict(IDs=proof['viewer_frames'], viewed=len(proof['viewer_frames']))
    report = audit(lines, channel, viewer, settings, short_witness=(FRAME, FRAME + 2))
    (case / 'terminal-proof.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    if report['blockers'] or report['resource_observations']['upstream_proof_snapshots'] != 12:
        raise ValueError('expected a closed window after all twelve AO and wave proof snapshots')
    outcomes = report['terminal_decisions']
    if (mode == 'native' and
        (outcomes[0]['outcome'] != 'stock' or not any(row['outcome'] == 'skip' for row in outcomes[1:]))):
        raise ValueError('expected initial stock fallback and at least one subsequent qualified terminal issue')
    return dict(world_ao_and_wave=proof, terminal=report)


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--case', type=Path, required=True)
    parser.add_argument('--player', type=Path, required=True)
    parser.add_argument('--mode', choices=('stock', 'native'), required=True)
    parser.add_argument('--stock-case', type=Path)
    parser.add_argument('--record-terminal', action='store_true', help='Replace the eligible guest draw with its fallback marker')
    parser.add_argument('--retire-terminal', action='store_true', help='Retire the final-copy marker before stock draw setup')
    args = parser.parse_args()
    if args.stock_case and args.mode != 'native':
        parser.error('pass --stock-case to the native case')
    try:
        print(json.dumps(run(args), indent=2))
    except (OSError, RuntimeError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
