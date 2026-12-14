import struct
import unittest

import numpy as np

from tools.native_scene.terminal_cut.bloom_mask import BloomMask, apply_mask, mask_seed_rgba16f
from tools.native_scene.terminal_cut.bloom_mask_report import witness


class BloomMaskTest(unittest.TestCase):
    def test_exact_uniform_layout(self):
        material = BloomMask.read(struct.pack('<8f', .25, .5, .25, .5, .25, -99, .5, 2))
        self.assertEqual(material.luminance_alpha, (.25, .5, .25, .5))
        self.assertEqual(material.cap_unused_gain_limit, (.25, -99, .5, 2))
        with self.assertRaises(ValueError):
            BloomMask.read(b'\0' * 31)

    def test_rgb_clips_before_luma_and_preserves_original_alpha(self):
        parameters = BloomMask((1, 0, 0, .5), (.25, 100, .5, 2))
        samples = np.array([[4, .5, 1, .75], [0.125, 1, 0, .25], [0, 1, 1, .25]], dtype=np.float32)
        actual = apply_mask(samples, parameters)
        expected = np.array([[.125, .03125, .0625, .046875],
                             [.015625, .125, 0, .03125],
                             [0, .0625, .0625, .015625]], dtype=np.float32)
        np.testing.assert_array_equal(actual, expected)

    def test_negative_saturated_luma_has_no_bloom(self):
        parameters = BloomMask((1, 0, 0, .5), (.25, 0, .5, 2))
        samples = np.array([[-1, 1, 1, .25]], dtype=np.float32)
        np.testing.assert_array_equal(apply_mask(samples, parameters), np.zeros((1, 4), dtype=np.float32))

    def test_full_seed_uses_texel_centers_and_opaque_sample_view(self):
        source = np.zeros((360, 640, 4), dtype=np.float16)
        source[0, 0] = (4, 0, 0, -1)
        source[0, 1] = (0, 4, 0, 0)
        source[1, 0] = (0, 0, 4, 20)
        material = BloomMask((1, 0, 0, .5), (.25, 100, .5, 2))
        image = mask_seed_rgba16f(source, material)
        np.testing.assert_array_equal(image[0, 0], np.full(4, .125, dtype=np.float16))
        np.testing.assert_array_equal(image[0, 1], [0, 0, 0, .25])
        np.testing.assert_array_equal(image[1, 0], [0, 0, 0, .25])

    def test_full_seed_stores_half_toward_zero(self):
        source = np.ones((360, 640, 4), dtype=np.float16)
        material = BloomMask((1, 0, 0, 0), (1, 0, 1.00075, 2))
        result = mask_seed_rgba16f(source, material)
        np.testing.assert_array_equal(result, np.ones((180, 320, 4), dtype=np.float16))

    def test_witness_joins_current_storage_and_raw_geometry(self):
        rows = [
            'begin 1380 10 20 100 200 1 1 0 0 0',
            'draw 1380 1379 392fa30 9000 a000 3 0 0 0 0 0 0',
            'raster 1380 0 180 320 -180 0 0 320 180 f 0 0 0 0 0 0 1 0 0',
            'polygon 1380 0 0 0 0 0 0',
            'blend 1380 0 0 0 0 0 0 0',
            'blend 1380 1 0 0 0 0 0 0',
            'blend-color 1380 0 0 0 0',
            'texture 1380 0 10 11 2000 1000 1000 3 320 180 5 1',
            'texture 1380 1 20 21 3000 1000 1000 3 320 180 1 1',
            'texture 1380 2 30 31 4000 1000 1000 3 640 360 1 2',
            'sampler 1380 5 1 0 0 0 1 0 3 0 1 0 0 0 0 1 0 1 0 0 0 0',
            'uniform 1380 3e800000 3f000000 3e800000 3f000000 3e800000 00000000 3f000000 40000000',
            'indices 1380 1 0 1 2',
            'attribute 1380 0 1 103 0 16 b000 48',
            'attribute 1380 1 1 103 8 16 b000 48',
        ]
        rows.extend(f'vertex 1380 {location} {corner} 8 00000000 00000000 00000000 00000000'
                    for location in range(2) for corner in range(3))
        frame, = witness((f'bloom-mask {row}' for row in rows), [1380])['frames']
        self.assertEqual(frame['viewport'], [0, 180, 320, -180, 0, 1])
        self.assertEqual(frame['luminance_alpha'], (.25, .5, .25, .5))
        self.assertEqual(frame['textures'][2]['pass_serial'], 2)
        overlap = [row.replace('30 31 4000', '30 31 3800') for row in rows]
        with self.assertRaisesRegex(ValueError, 'storage overlaps'):
            witness((f'bloom-mask {row}' for row in overlap), [1380])


if __name__ == '__main__':
    unittest.main()
