from dataclasses import replace
from struct import pack_into
import unittest

from tools.native_scene.capture import Capture, Record
from tools.native_scene.house_capture.overlay import overlay_house
from tools.native_scene.house_capture.placement import PlayerHouse, select_matrices, select_roots
from tools.native_scene.house_capture.shell import _primary_matrix


def root(*, actor=2, frame=1380, setter=0x602480, x=405):
    words = bytearray(128)
    pack_into('<12f', words, 0, x, 15, 670, 405, 15, 670, 405, 15, 670, 1, 1, 1)
    return Record(40, 0, frame, (1, actor, 3, 0x2967D38, setter, 0), bytes(words))


class HouseCaptureTest(unittest.TestCase):
    def test_current_frame_typed_observation(self):
        rows = (root(frame=1379), root(setter=0x123), root(), root())
        placed, = select_roots(Capture(1380, rows))
        self.assertEqual(placed.translation, (405, 15, 670))
        self.assertEqual(placed.spawn_translation, (405, 15, 670))
        self.assertEqual(placed.body_scale, (1, 1, 1))

    def test_conflicting_placement_and_bad_site_are_rejected(self):
        with self.assertRaisesRegex(ValueError, 'changed'):
            select_roots(Capture(1380, (root(), root(x=420))))
        with self.assertRaisesRegex(ValueError, 'invalid typed'):
            select_roots(Capture(1380, (replace(root(), fields=(1, 2, 3, 99, 4, 0)),)))

    def test_world_matrix_preserves_rotation_and_requires_live_identity(self):
        yaw = (0, 0, 1, 405, 0, 1, 0, 15, -1, 0, 0, 670)
        words = bytearray(128)
        pack_into('<12f', words, 0, *yaw)
        record = Record(41, 0, 1380, (2, 3, 0x602478, 0, 0, 0), bytes(words))
        matrices = select_matrices(Capture(1380, (record, record)))
        house = PlayerHouse((81, 132), 0, 2, 'wall', 'roof', 'door')
        self.assertEqual(_primary_matrix(house, matrices), yaw)
        with self.assertRaisesRegex(ValueError, 'requires a verified zero-angle'):
            _primary_matrix(replace(house, angle=1), matrices)
        with self.assertRaisesRegex(ValueError, 'expected one typed'):
            _primary_matrix(house, ())
        with self.assertRaisesRegex(ValueError, 'rigid body basis'):
            _primary_matrix(house, ((2,) + yaw[1:],))
        with self.assertRaisesRegex(ValueError, 'invalid typed'):
            select_matrices(Capture(1380, (replace(record, fields=(2, 3, 0, 0, 0, 0)),)))

    def test_overlay_contains_one_observation_of_live_arguments(self):
        source = '  { uint64_t t = x8; x30 = NXB + 0x2967d3cull; guest_call(); }'
        changed = overlay_house(source)
        self.assertIn('x19,nx::ld<uint64_t>(x31+0x10),x0,x1,x8,NXB', changed)
        self.assertLess(changed.index('native_house_capture::live_root'), changed.index('guest_call'))
        with self.assertRaisesRegex(ValueError, 'Expected one generated marker'):
            overlay_house(source + '\n' + source)


if __name__ == '__main__':
    unittest.main()
