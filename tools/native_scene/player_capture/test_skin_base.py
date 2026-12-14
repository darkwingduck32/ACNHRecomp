from unittest import TestCase

from tools.native_scene.player_capture.skin_base import bake_skin_base
from tools.native_scene.snapshot import Texture


class SkinBaseTest(TestCase):
    def test_tint_multiplies_linear_light_with_srgb_output(self):
        raw = Texture(2, 1, bytes((255, 128, 10, 32, 0, 255, 255, 255)))
        baked = bake_skin_base(raw, (0.5, 0.5, 0.5, 1.0))
        self.assertEqual(baked, Texture(2, 1, bytes((188, 92, 5, 32, 0, 188, 188, 255))))
        self.assertEqual(bake_skin_base(raw, (1, 1, 1, 1)), raw)

    def test_rejects_nonfinite_or_nonopaque_tint(self):
        raw = Texture(1, 1, bytes(4))
        for tint in ((float('nan'), 1, 1, 1), (1, 1, 1, 0)):
            with self.subTest(tint=tint), self.assertRaisesRegex(ValueError, 'const_color0'):
                bake_skin_base(raw, tint)
