import unittest

from tools.native_scene.tree_capture.canopy import decode_linear_base, pack_masked_preview


class CanopyMapTest(unittest.TestCase):
    def test_bc4_keeps_its_single_channel(self):
        block = bytes((64, 255, 0, 0, 0, 0, 0, 0))
        decoded = decode_linear_base(0x1D01, 4, 4, block)
        self.assertEqual(decoded.mode, 'L')
        self.assertEqual(decoded.tobytes(), bytes((64,)) * 16)

    def test_rgba_preserves_channel_order(self):
        values = bytes((1, 2, 3, 4, 5, 6, 7, 8))
        self.assertEqual(decode_linear_base(0x0B06, 2, 1, values).tobytes(), values)

    def test_incomplete_map_is_rejected(self):
        with self.assertRaisesRegex(ValueError, 'base mip'):
            decode_linear_base(0x1D01, 5, 4, bytes(8))

    def test_pack_preserves_opacity_bytes_and_resamples_only_brightness(self):
        opacity = decode_linear_base(0x1D01, 2, 1, bytes((20, 220, 8, 0, 0, 0, 0, 0)))
        gray = decode_linear_base(0x1D01, 1, 1, bytes((73, 255, 0, 0, 0, 0, 0, 0)))
        packed = pack_masked_preview(gray, opacity)
        self.assertEqual((packed.width, packed.height), (2, 1))
        self.assertEqual(packed.rgba, bytes((73, 73, 73, 20, 73, 73, 73, 220)))
