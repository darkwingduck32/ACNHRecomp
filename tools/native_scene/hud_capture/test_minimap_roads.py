import unittest

from ..snapshot import Mesh
from .minimap import Tile
from .minimap_geography import _draw_roads


class MinimapRoadTests(unittest.TestCase):
    def test_path_placement_uses_the_live_variant_and_rotation(self):
        key = 2 << 16 | 3
        mesh = Mesh(((-5, 0, -5), (5, 0, -5), (-5, 0, 5)), (0, 1, 2))
        road_color = bytes((180, 120, 50))
        surfaces = {key: (mesh, road_color)}

        def draw(variant, rotation):
            pixels = bytearray(8 * 8 * 3)
            tile = Tile(0, 0, 0, 2, variant, rotation, 0)
            drawn = _draw_roads(pixels, (8, 8), (2, 2), 4, [tile], surfaces, {})
            painted = {(x, y) for x in range(8) for y in range(8)
                       if pixels[(y * 8 + x) * 3:(y * 8 + x + 1) * 3] == road_color}
            return drawn, painted

        count, paint = draw(3, 0)
        self.assertEqual(count, 1)
        self.assertIn((2, 2), paint)
        self.assertNotIn((5, 5), paint)
        self.assertTrue(all(2 <= x < 6 and 2 <= y < 6 for x, y in paint))
        self.assertEqual(draw(3, 1), (1, {(y, 7 - x) for x, y in paint}))
        self.assertEqual(draw(4, 0), (0, set()))
