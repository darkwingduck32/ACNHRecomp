import unittest

from tools.native_scene.player_capture.body import skin_positions


IDENTITY = (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0)


class BodySkinTest(unittest.TestCase):
    def test_inverse_bind_then_weighted_world_pose(self):
        rotate = (0, -1, 0, 10, 1, 0, 0, 20, 0, 0, 1, 30)
        inverse = (1, 0, 0, -2, 0, 1, 0, 0, 0, 0, 1, 0)
        value, = skin_positions(((3, 4, 5),), ((0, 1, 0, 0),), ((255, 0, 0, 0),),
                                (0, 1), (inverse, IDENTITY), (rotate, IDENTITY))
        self.assertEqual(value, (6, 21, 35))

    def test_zero_weight_padding_index_is_ignored(self):
        value, = skin_positions(((1, 2, 3),), ((0, 255, 255, 255),), ((255, 0, 0, 0),),
                                (0,), (IDENTITY,), (IDENTITY,))
        self.assertEqual(value, (1, 2, 3))

    def test_influential_unknown_index_is_rejected(self):
        with self.assertRaisesRegex(ValueError, 'skin matrix'):
            skin_positions(((1, 2, 3),), ((0, 1, 1, 1),), ((254, 1, 0, 0),),
                           (0,), (IDENTITY,), (IDENTITY,))
