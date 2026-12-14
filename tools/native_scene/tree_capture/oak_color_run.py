"""Run the mature oak witness with the copied-save reference launcher."""
from unittest.mock import patch

from ..reference_capture import run as reference


def main():
    import run_game

    create_reference_run = run_game.create_run

    def create_oak_run(*args):
        env = create_reference_run(*args)
        env.update(NX_NATIVE_OAK_COLOR_WITNESS='1', NX_DRAW_MERGE='0', NX_VISIBLE_GROUP='0')
        return env

    with patch.object(run_game, 'create_run', create_oak_run):
        reference.main()


if __name__ == '__main__':
    main()
