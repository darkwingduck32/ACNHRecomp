"""Run both private water and World AO recording experiments in one copied-save case."""
import os
from unittest.mock import patch

from ..world_ao import run_splice


def main():
    wave_mode = os.environ.get('NX_NATIVE_RIVER_WAVE_NATIVE')
    if wave_mode not in {'1', 'stock'}:
        raise SystemExit('Set NX_NATIVE_RIVER_WAVE_NATIVE to 1 or stock for the wave marker')

    import run_game

    create_run = run_game.create_run

    def configure(*args):
        env = create_run(*args)
        env.update(NX_NATIVE_RIVER_MATERIAL_WITNESS='1', NX_NATIVE_RIVER_WAVE_WITNESS='1',
                   NX_NATIVE_RIVER_WAVE_NATIVE=wave_mode, NX_NATIVE_RIVER_WAVE_MARKER='1',
                   NX_NATIVE_RIVER_WAVE_ORIGIN='1', NX_PARALLEL_PLAN='0', NX_PARALLEL_REPLAY='0',
                   NX_SNAP_RAW='1', NX_PIPELINED='0', NX_ASYNC_GPU='0', NX_PRESENT_THREAD='0')
        if os.environ.get('NX_NATIVE_RIVER_WAVE_NONZERO') == '1':
            env['NX_NATIVE_RIVER_WAVE_NONZERO'] = '1'
        return env

    with patch.object(run_game, 'create_run', configure):
        run_splice.main()


if __name__ == '__main__':
    main()
