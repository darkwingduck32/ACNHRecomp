import unittest

from tools.native_scene.player_capture.hair_base import HairGeometry, clip_hair_coverage


class HairCoverageTests(unittest.TestCase):
    def setUp(self):
        self.hair = HairGeometry(((0, 0, 0), (2, 0, 0), (0, 2, 0)), (0, 1, 2),
                                 ((0, 0), (1, 0), (0, 1)),
                                 ((255, 0, 0, 255), (0, 255, 0, 255), (0, 255, 0, 255)))

    def test_partial_triangle_matches_coverage_boundary(self):
        mesh = clip_hair_coverage(self.hair, (1, 0, 0, 0), 0.5, 1, 1)
        self.assertEqual(mesh.indices, (3, 0, 4))
        self.assertEqual(mesh.positions[3:], ((0, 1, 0), (1, 0, 0)))
        self.assertEqual(mesh.texcoords[3:], ((0, 0.5), (0.5, 0)))

    def test_supported_alpha_state(self):
        self.assertEqual(clip_hair_coverage(self.hair, (0, 0, 1, 0), 0.5, 1, 1).indices, ())
        self.assertEqual(clip_hair_coverage(self.hair, (0, 0, 0, 0.5), 0.5, 1, 1).indices, (0, 1, 2))
        with self.assertRaises(ValueError):
            clip_hair_coverage(self.hair, (1, 0, 0, 0), 0.5, 0, 1)
