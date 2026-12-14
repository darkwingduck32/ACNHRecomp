"""Pin the reference renderer's clip-space conversion."""
import unittest

from camera import vulkan_view_projection


class CameraTests(unittest.TestCase):
    def test_view_then_projection_with_top_down_vulkan_y_and_zero_to_one_z(self):
        view = (1, 0, 0, -2, 0, 1, 0, -3, 0, 0, 1, -4)
        projection = (2, 0, 0, 0, 0, 3, 0, 0, 0, 0, -2, -3, 0, 0, -1, 0)
        actual = vulkan_view_projection(view, projection)
        expected = (2, 0, 0, -4, 0, -3, 0, 9, 0, 0, -1.5, 4.5, 0, 0, -1, 4)
        self.assertEqual(actual, expected)

    def test_wrong_view_layout_is_rejected(self):
        with self.assertRaisesRegex(ValueError, 'view matrix'):
            vulkan_view_projection((0,) * 16, (0,) * 16)


if __name__ == '__main__':
    unittest.main()
