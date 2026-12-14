import unittest

from PIL import Image

from tools.native_scene.player_capture.tops import pack_opacity


class TopsMapTest(unittest.TestCase):
    def test_base_color_alpha_is_replaced_by_authored_opacity(self):
        color = Image.new('RGBA', (1, 1), (35, 76, 90, 200))
        opacity = Image.frombytes('L', (2, 1), bytes((0, 160)))
        result = pack_opacity(color, opacity)
        self.assertEqual(result.rgba, bytes((35, 76, 90, 0, 35, 76, 90, 160)))
