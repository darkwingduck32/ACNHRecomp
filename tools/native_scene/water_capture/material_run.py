"""Run the ordinary river material witness with an explicit copied-save environment."""
import os
from unittest.mock import patch

from ..reference_capture import run as reference


def main():
    import run_game

    create_run = run_game.create_run

    def configure(*args):
        env = create_run(*args)
        env.update(NX_NATIVE_RIVER_MATERIAL_WITNESS='1', NX_DRAW_MERGE='0', NX_VISIBLE_GROUP='0')
        if os.environ.get('NX_NATIVE_RIVER_WAVE_WITNESS') == '1':
            env.update(NX_NATIVE_RIVER_WAVE_WITNESS='1', NX_SNAP_RAW='1', NX_PIPELINED='0',
                       NX_ASYNC_GPU='0', NX_PRESENT_THREAD='0')
            if os.environ.get('NX_NATIVE_RIVER_WAVE_NONZERO') == '1':
                env['NX_NATIVE_RIVER_WAVE_NONZERO'] = '1'
            if (native := os.environ.get('NX_NATIVE_RIVER_WAVE_NATIVE')) in {'1', 'stock'}:
                env['NX_NATIVE_RIVER_WAVE_NATIVE'] = native
            if os.environ.get('NX_NATIVE_RIVER_WAVE_ORIGIN') == '1':
                env['NX_NATIVE_RIVER_WAVE_ORIGIN'] = '1'
        return env

    with patch.object(run_game, 'create_run', configure):
        reference.main()


if __name__ == '__main__':
    main()
