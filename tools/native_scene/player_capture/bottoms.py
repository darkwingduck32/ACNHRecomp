"""Load the captured worn jeans with authored color and opacity maps."""

from .tops import _load_masked_clothing


def load_player_bottoms(capture, game_root, untiler, *, bone_palette=None):
    return _load_masked_clothing(
        capture, game_root, untiler, 'bottoms', 4186, 'PlayerBottomsPantsNormal',
        'BottomsTexPantsNormalDenim1', 'mBottoms', (15, 13, 0), (320, 160), (256, 128),
        bone_palette=bone_palette,
    )
