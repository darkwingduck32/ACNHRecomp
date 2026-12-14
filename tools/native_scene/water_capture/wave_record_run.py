"""Enable the private wave recording marker on the existing bounded material runner."""
import os
from unittest.mock import patch

from . import material_run


def main():
    mode = os.environ.get('NX_NATIVE_RIVER_WAVE_NATIVE')
    if mode not in {'1', 'stock'} or os.environ.get('NX_NATIVE_RIVER_WAVE_WITNESS') != '1':
        raise SystemExit('Select the wave witness and native or forced-stock mode before running the marker proof')
    import run_game

    create_run = run_game.create_run

    def configure(*args):
        env = create_run(*args)
        env.update(NX_NATIVE_RIVER_WAVE_MARKER='1', NX_PARALLEL_PLAN='0', NX_PARALLEL_REPLAY='0')
        return env

    with patch.object(run_game, 'create_run', configure):
        material_run.main()


if __name__ == '__main__':
    main()
