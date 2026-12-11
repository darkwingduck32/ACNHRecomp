import unittest
from unittest.mock import patch

from PIL import Image

from .minimap_infrastructure import DECORATION, LAYER_SIZE, _bridge_span, decode_layer, draw_layer


class MinimapInfrastructureTests(unittest.TestCase):
    def test_incline_follows_rotation_and_position_from_the_layout(self):
        art = Image.new('RGBA', (6, 4))
        art.paste((255, 200, 0, 255), (3, 1, 6, 3))
        initial = (2, 6, 4, -6, 0, 1, 0, 0, 1, 1)
        changed = (2, 6, 4, 7, 5, 0, -1, 1, 0, 1)

        def pixels(decoration):
            wire = DECORATION.pack(*decoration).ljust(LAYER_SIZE, b'\0')
            with patch('tools.native_scene.hud_capture.minimap_infrastructure._icon', return_value=art):
                return draw_layer((32, 32), decode_layer(wire), None, None, None).getbbox()

        self.assertEqual(pixels(initial), (10, 15, 13, 17))
        self.assertEqual(pixels(changed), (22, 8, 24, 11))

    def test_bridge_retains_mirrored_caps_as_the_span_changes(self):
        cap = Image.new('RGBA', (2, 2), (140, 90, 40, 255))
        cap.putpixel((0, 0), (230, 210, 170, 255))
        for width in (8, 13.5):
            span = _bridge_span(cap, width, 2)
            left_end, right_end = span.getpixel((0, 0)), span.getpixel((span.width - 1, 0))
            self.assertEqual((left_end, right_end), ((230, 210, 170, 255),) * 2)
            self.assertEqual(span.getpixel((span.width // 2, 0)), (140, 90, 40, 255))

    def test_old_layouts_and_invalid_transforms(self):
        self.assertEqual(decode_layer(b''), [])
        self.assertEqual(decode_layer(bytes(LAYER_SIZE)), [])
        collapsed = DECORATION.pack(4, 14, 8, 47, -97, 1, 1, 1, 1, 1)
        with self.assertRaises(ValueError):
            decode_layer(collapsed.ljust(LAYER_SIZE, b'\0'))
