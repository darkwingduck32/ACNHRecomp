import unittest

import numpy as np

from tools.native_scene.water_capture.wave_field import WaveField, solve_field


class WaveFieldTests(unittest.TestCase):
    def setUp(self):
        self.history = np.zeros((2, 4, 2), dtype=np.float16)
        self.power = np.zeros((2, 4), dtype=np.float16)
        self.history[0, 0, :] = (1.0, 0.5)
        self.power[0, 0] = 0.25
        self.simulation = WaveField((0.25, 0.5), -0.5, 0.75, 0.125)

    def test_updates_two_channels_and_writes_normals_from_the_rounded_height(self):
        height, normals = solve_field(self.history, self.power, self.simulation, (0.25, 0.5), 2, (1, 1),
                                      address=('repeat', 'clamp'))
        np.testing.assert_array_equal(height[0, :, 0], [0.8125, 0.125, 0, 0.125])
        np.testing.assert_array_equal(height[0, :, 1], [1.25, 0, 0, 0])
        expected_x = 0.8125 / (1 + 0.8125 ** 2 + 0.125 ** 2) ** 0.5
        self.assertEqual(float(normals[0, 1, 0]), float(np.float16(expected_x)))
        self.assertEqual(normals.dtype, np.float16)

    def test_masked_stages_preserve_the_destination_texels(self):
        mask = np.array([[1, 0, 1, 0], [0, 1, 0, 1]], dtype=np.float32)
        previous_height = np.full((2, 4, 2), 0.5, dtype=np.float16)
        previous_normal = np.full_like(previous_height, -0.5)
        height, normal = solve_field(self.history, self.power, self.simulation, (0.25, 0.5), 1, (1, 1),
                                     address=('clamp', 'clamp'), mask=mask, previous_height=previous_height,
                                     previous_normal=previous_normal)
        np.testing.assert_array_equal(height[mask == 0], previous_height[mask == 0])
        np.testing.assert_array_equal(normal[mask == 0], previous_normal[mask == 0])
        with self.assertRaisesRegex(ValueError, 'destinations'):
            solve_field(self.history, self.power, self.simulation, (0.25, 0.5), 1, (1, 1),
                        address=('clamp', 'clamp'), mask=mask)

    def test_refuses_fractional_offsets_and_coincident_normal_extent(self):
        with self.assertRaisesRegex(ValueError, 'texel centers'):
            solve_field(self.history, self.power, WaveField((0.2, 0.5), -0.5, 0.75, 0.125), (0.25, 0.5),
                        1, (1, 1), address=('clamp', 'clamp'))
        with self.assertRaisesRegex(ValueError, 'nonzero range'):
            solve_field(self.history, self.power, self.simulation, (0.25, 0.5), 1, (1, 0),
                        address=('clamp', 'clamp'))
