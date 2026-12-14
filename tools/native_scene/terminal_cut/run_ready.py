"""Observe when the exact native image becomes available around the stock terminal draw."""
import os
from unittest.mock import patch

from ..presentation_capture import run as presentation


def main():
    import run_game

    original = run_game.create_run

    def create_run(*args):
        env = original(*args)
        env.update(NX_TERMINAL_FIRST=os.environ.get('NX_TERMINAL_FIRST', '1380'),
                   NX_TERMINAL_LAST=os.environ.get('NX_TERMINAL_LAST', '1382'),
                   NX_VISIBLE_GROUP='0', NX_DRAW_MERGE='0')
        return env

    with patch.object(run_game, 'create_run', create_run):
        presentation.main()


if __name__ == '__main__':
    main()
