import unittest
from dataclasses import replace

from tools.native_scene.player_capture.eye_base import EyeInputs, bake_eye_base
from tools.native_scene.snapshot import Instance, Mesh, Texture


class EyeBaseTests(unittest.TestCase):
    def setUp(self):
        self.inputs = EyeInputs(
            Mesh((), ()), Instance(0, (1, 1, 1, 1), ()),
            Texture(3, 1, bytes((0, 0, 0, 0, 0, 0, 0, 255, 255, 128, 0, 255))),
            bytes((255, 0, 0)), (0.25, 0, 0, 1), 'eye', 'albedo', 'mix', 1)

    def test_affine_iris_and_skin_mask(self):
        result = bake_eye_base(self.inputs, iris_rgb=(0, 0.25, 0))
        self.assertEqual(result.rgba[:8], bytes((137, 0, 0, 255, 0, 137, 0, 255)))
        self.assertEqual(result.rgba[8], 255)
        self.assertGreater(result.rgba[9], 128)

    def test_rejects_missing_grid_and_nonfinite_iris(self):
        with self.assertRaises(ValueError):
            bake_eye_base(replace(self.inputs, mix_red=b''), iris_rgb=(0, 0, 0))
        with self.assertRaises(ValueError):
            bake_eye_base(self.inputs, iris_rgb=(0, float('nan'), 0))
