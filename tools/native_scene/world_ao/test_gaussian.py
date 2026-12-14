from pathlib import Path
import unittest

import numpy as np

from tools.native_scene.world_ao.gaussian import authored_kernel, blur, linear_clamp, round_half_toward_zero


class WorldAoGaussianTests(unittest.TestCase):
    def test_linear_sampling_uses_clamped_edges_and_eight_fractional_bits(self):
        source = np.array([[0, 8, 16]], dtype=np.float16)
        np.testing.assert_array_equal(linear_clamp(source, 1, 1.3846000433), [[11.0625, 16, 16]])
        np.testing.assert_array_equal(linear_clamp(source, 1, -1.3846000433), [[0, 0, 4.9375]])

    def test_half_render_write_rounds_both_signs_toward_zero(self):
        source = np.array([-1.0008, 1.0008, -1.0013, 1.0013], dtype=np.float32)
        np.testing.assert_array_equal(round_half_toward_zero(source), [-1, 1, -1.0009765625, 1.0009765625])

    def test_world_ao_retains_raw_red_and_alpha_and_copies_blurred_red_to_green_and_blue(self):
        source = np.zeros((9, 9, 4), dtype=np.float16)
        source[4, 4, 0] = 1
        source[..., 3] = -0.0
        result = blur(source)
        np.testing.assert_array_equal(result[..., (0, 3)].view('<u2'), source[..., (0, 3)].view('<u2'))
        np.testing.assert_array_equal(result[..., 1], result[..., 2])
        self.assertEqual(float(result[4, 4, 1]), 0.051513671875)
        self.assertGreater(float(result[4, 3, 1]), float(result[4, 2, 1]))
        self.assertAlmostEqual(float(result[0, 0, 1]), (0.07027027 * 59 / 256) ** 2, delta=0.0000003)

    def test_pinned_agl_variants_embed_the_same_binary_kernel(self):
        romfs = Path(__file__).resolve().parents[3] / 'private/game/romfs'
        asset = romfs / 'System/Agl/agl_resource.Nin_NX_NVN.release.szs'
        if not asset.is_file():
            self.skipTest('local AGL shader archive unavailable')
        self.assertEqual(authored_kernel(romfs), (
            bytes.fromhex('933ab13ff0c44e40'), bytes.fromhex('dce98f3dc679683e18e7a13e')))

