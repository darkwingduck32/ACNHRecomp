from math import inf, pi
import unittest

from .geometry import clip_position, depth_coordinate


IDENTITY = ((1, 0, 0, 0), (0, 1, 0, 0), (0, 0, 1, 0))
ZERO = (0, 0, 0, 0)


class ShadowGeometryTests(unittest.TestCase):
    def test_world_waves_precede_light_camera(self):
        model = (*IDENTITY[:2], (0, 0, 1, 0.25))
        view = (*IDENTITY[:2], (0, 0, 2, -1))
        projection = (*IDENTITY, (0, 0, 0, 1))
        clip = clip_position((1, .5, 0), model, view, projection,
                             (pi / 6, 2, 0, 4), (90, 2, .125, 9000))
        for got, expected in zip(clip, (2, .5, 0, 1)):
            self.assertAlmostEqual(got, expected)
        self.assertAlmostEqual(depth_coordinate(clip), 0.5)

    def test_shadow_ignores_circular_drum_angle(self):
        projection = (*IDENTITY, (0, 0, 0, 1))
        args = ((0, 0, -1), IDENTITY, IDENTITY, projection, ZERO)
        self.assertEqual(clip_position(*args, (100, 0, .5, 160)),
                         clip_position(*args, (0, 0, .5, 320)))
        self.assertEqual(depth_coordinate((0, 0, -1, 1)), 0)
        self.assertEqual(depth_coordinate((0, 0, 1, 1)), 1)

    def test_invalid_geometry_rejected(self):
        projection = (*IDENTITY, (0, 0, 0, 1))
        with self.assertRaises(ValueError):
            clip_position((inf, 0, 0), IDENTITY, IDENTITY, projection, ZERO, ZERO)
        with self.assertRaises(ValueError):
            depth_coordinate((0, 0, 2, 1))
