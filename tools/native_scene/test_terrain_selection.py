from pathlib import Path
from struct import pack
import unittest
from unittest.mock import patch

from tools.native_scene.bfres_geometry import Section
from tools.native_scene.capture import Capture, Record
from tools.native_scene.terrain_selection import projection_row, select_terrain


def projection(caller, far, aspect, x_scale, frame=1380):
    values = [0.0] * 32
    values[0], values[17], values[22] = x_scale, far, aspect
    return Record(4, 0, frame, (0, 0, caller, 0, 0, 0), pack('<32f', *values))


class TerrainSelectionTests(unittest.TestCase):
    def test_field_projection_requires_frame_caller_clips_and_aspect(self):
        capture = Capture(1380, (
            projection(11, 100000, 16 / 9, 1.9, frame=1379),
            projection(21, 100000, 16 / 9, 1.9),
            projection(11, 100000, 1, 1.9),
            projection(11, 1587, 16 / 9, 2.0),
            projection(11, 100000, 16 / 9, 2.0),
        ))
        self.assertEqual(projection_row(capture, 11, 100000, 16 / 9), 4)

    def test_ambiguous_projection_is_rejected(self):
        capture = Capture(1380, (projection(11, 100000, 16 / 9, 1.9), projection(11, 100000, 16 / 9, 2.0)))
        with self.assertRaisesRegex(ValueError, 'different matrices'):
            projection_row(capture, 11, 100000, 16 / 9)

    def test_outdoor_projection_accepts_the_pinned_refresh_of_the_same_object(self):
        refresh = projection(0x37E567C, 100000, 16 / 9, 2.0)
        capture = Capture(1380, (refresh, projection(0x3883AB0, 451, 16 / 9, 1.9)))
        self.assertEqual(projection_row(capture, 0x3883AB0, 100000, 16 / 9), 0)
        with self.assertRaisesRegex(ValueError, 'different matrices'):
            projection_row(Capture(1380, (*capture.rows, projection(0x3883AB0, 100000, 16 / 9, 1.9))),
                           0x3883AB0, 100000, 16 / 9)

    @patch('tools.native_scene.terrain_selection.model_sections')
    def test_river_bed_opt_in_uses_only_the_matching_river_archive(self, sections):
        sections.return_value = (Section('GrassyEdge', 'mGrass', 1), Section('Bed', 'mRiver', 1),
                                 Section('Ambiguous', 'mRiver', 2))
        capture = Capture(1380, (
            Record(3, 0, 1380, (0, 0, 21, 0, 0, 0), bytes(128)),
            projection(11, 100000, 16 / 9, 1.9),
            Record(7, 0, 1380, (0, 0, 1280, 720, 0, 0), bytes(128)),
            Record(1, 0, 1380, (5, 1, 0, 10, 0, 0), bytes(128)),
            Record(2, 0, 1380, (5, 1, 0, 0, 0, 0), bytes(124) + pack('<I', 1)),
            Record(1, 0, 1380, (5, 2, 0, 11, 0, 0), bytes(128)),
            Record(2, 0, 1380, (5, 2, 0, 0, 0, 0), bytes(124) + pack('<I', 1)),
        ))
        identities = {'0xa': {'candidates': ['FldUnitRiver', 'River4A_0']},
                      '0xb': {'candidates': ['FldUnit', 'Base_0']}}
        default = select_terrain(capture, identities, Path('romfs'), 21, 11, 100000)
        self.assertEqual([item['asset']['shape'] for item in default['items']], ['GrassyEdge'] * 2)
        bed = select_terrain(capture, identities, Path('romfs'), 21, 11, 100000, river_bed=True)
        self.assertEqual([item['asset']['shape'] for item in bed['items']], ['GrassyEdge', 'Bed', 'GrassyEdge'])
        self.assertEqual((bed['items'][1]['enqueue'], bed['items'][1]['accepted']), (3, 4))
