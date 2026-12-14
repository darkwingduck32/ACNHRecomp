from types import SimpleNamespace
import unittest
from unittest.mock import patch

from tools.native_scene.house_capture.door import (
    IDENTITY, DoorSection, pose_vertices, select_closed_palette, select_palettes, world_matrix,
)


class DoorPoseTest(unittest.TestCase):
    def test_world_columns_and_per_vertex_bone(self):
        identity = world_matrix((1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1))
        door = world_matrix((1, 0, 0, 0, 0, 0, -1, 0, 0, 1, 0, 0, 400, 17, 669, 1))
        knob = world_matrix((1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 396, 26, 670, 1))
        section = DoorSection('frame', SimpleNamespace(positions=((1, 2, 3), (0, 1, 2))), (1, 2), 'mDoorR', 3)
        self.assertEqual(pose_vertices(section, (identity, door, knob)), ((401, 20, 667), (396, 27, 672)))

    def test_nonaffine_palette_is_rejected(self):
        with self.assertRaisesRegex(ValueError, 'column-major'):
            world_matrix((1, 0, 0, 1, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0))

    def test_guest_columns_have_zero_padding(self):
        self.assertEqual(world_matrix((1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 4, 5, 6, 0)),
                         (1, 0, 0, 4, 0, 1, 0, 5, 0, 0, 1, 6))

    def test_two_bone_capture_and_legacy_three_bone_capture(self):
        def row(index, total):
            return SimpleNamespace(kind=43, frame=12, subtype=index, fields=(1, 2, 3, 0x38D6DAC, total, 0),
                                   floats=lambda *_: (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1))

        capture = SimpleNamespace(frame=12, rows=[row(0, 2), row(1, 2)])
        self.assertEqual(select_palettes(capture), {(1, 2, 3): (IDENTITY,) * 2})
        capture.rows = [row(0, 0), row(1, 0)]
        self.assertEqual(select_palettes(capture), {})
        capture.rows.append(row(2, 0))
        self.assertEqual(select_palettes(capture), {(1, 2, 3): (IDENTITY,) * 3})

    @patch('tools.native_scene.house_capture.door._authored_bone', return_value=IDENTITY)
    @patch('tools.native_scene.house_capture.door.select_palettes')
    def test_only_unique_closed_pose_matches(self, live, authored):
        arguments = (None, None, 'wall', IDENTITY, None, 'HouseDoorWindowAR')
        stable = (IDENTITY,) * 3
        live.return_value = {(1, 2, 3): stable}
        self.assertEqual(select_closed_palette(*arguments), (stable, None))
        live.return_value[(2, 3, 4)] = stable
        self.assertEqual(select_closed_palette(*arguments), (None, 'no unique door at the authored wall socket'))
        moved = (*IDENTITY[:-1], 1)
        live.return_value = {(1, 2, 3): (IDENTITY, moved, IDENTITY)}
        self.assertEqual(select_closed_palette(*arguments), (None, 'live door pose differs from the authored closed pose'))


if __name__ == '__main__':
    unittest.main()
