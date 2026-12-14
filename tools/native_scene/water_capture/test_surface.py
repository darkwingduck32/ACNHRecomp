from struct import pack_into
import unittest

from tools.native_scene.capture import Capture, Record
from tools.native_scene.water_capture.surface import RIVER_MESH, select_surface


def publication(*, frame=1380, slot=1, x=42):
    words = bytearray(128)
    pack_into('<12f', words, 0, 10, 0, 0, x * 10, 0, 1, 0, -4.75, 0, 0, 10, 650)
    return Record(20, 0, frame, (5, slot, 0x14B1820, 4, 0, 0), bytes(words))


def acceptance(*, frame=1380, slot=1, selector=0, mode=5):
    words = bytearray(128)
    pack_into('<iifIIII', words, 8, 42, 65, -4.75, 1, 0, selector, 0)
    pack_into('<I', words, 40, 4)
    return Record(21, 0, frame, (5, slot, 0x14B60F8, 22, mode, 2), bytes(words))


class WaterSurfaceTest(unittest.TestCase):
    def test_exact_match_and_repeated_draw(self):
        tiles, omissions = select_surface(Capture(1380, (publication(), acceptance(), acceptance())))
        self.assertEqual(len(tiles), 1)
        self.assertEqual(tiles[0].bounds, ((420, -4.75, 650), (430, -4.75, 660)))
        self.assertEqual((tiles[0].published, tiles[0].accepted), (0, 1))
        self.assertEqual(omissions, {'repeated_transform': 1})

    def test_different_frame_unsupported_selector_and_matrix_mismatch(self):
        rows = (publication(frame=1379), acceptance(), acceptance(selector=1),
                acceptance(mode=4), publication(x=41), acceptance())
        tiles, omissions = select_surface(Capture(1380, rows))
        self.assertEqual(tiles, [])
        self.assertEqual(omissions, {'no_same_frame_producer': 1, 'other_surface_class_or_selector': 1,
                                     'unsupported_mesh_layout': 1, 'producer_layout_or_transform_mismatch': 1})

    def test_triangles_face_up(self):
        vertices = RIVER_MESH.positions
        indices = RIVER_MESH.indices
        for start in (0, 3):
            a, b, c = (vertices[i] for i in indices[start:start + 3])
            self.assertEqual((b[2] - a[2]) * (c[0] - a[0]) - (b[0] - a[0]) * (c[2] - a[2]), 1)


if __name__ == '__main__':
    unittest.main()
