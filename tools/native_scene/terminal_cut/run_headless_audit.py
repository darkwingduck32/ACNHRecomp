"""Use the standard external-channel launcher with the bounded terminal witness enabled."""
import os
from unittest.mock import patch

from ..presentation_capture import run as presentation


def main():
    import run_game

    first = int(os.environ.get('NX_TERMINAL_FIRST', '1380'))
    last = int(os.environ.get('NX_TERMINAL_LAST', '1382'))
    cut = os.environ.get('NX_TERMINAL_HEADLESS_CUT', '0')
    if not 2 <= first <= last or last - first >= 16:
        raise ValueError('choose at most 16 consecutive terminal replay frames')
    if cut not in ('0', '1', 'force-stock'):
        raise ValueError('choose NX_TERMINAL_HEADLESS_CUT=0, 1 or force-stock')
    if cut != '0' and (first, last) != (1380, 1382):
        raise ValueError('the terminal issue experiment is pinned to replays 1380–1382')
    original = run_game.create_run

    def setup(*args):
        env = original(*args)
        env.update(NX_TERMINAL_FIRST=str(first), NX_TERMINAL_LAST=str(last),
                   NX_NATIVE_FEEDBACK_FIRST=str(first - 1), NX_NATIVE_FEEDBACK_LAST=str(last + 3),
                   NX_NATIVE_FEEDBACK_WRITEBACK_DIGEST='1',
                   NX_DRAW_MERGE='0', NX_VISIBLE_GROUP='0', NX_LIVE='0', NX_FRAMEGEN='0')
        if cut != '0':
            env.update(NX_TERMINAL_HEADLESS_CUT=cut, NX_TERMINAL_CLOSED_INPUT='1')
        return env

    with patch.object(run_game, 'create_run', setup):
        presentation.main()


if __name__ == '__main__':
    main()
