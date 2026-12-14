import struct
import unittest

from ..camera import OUTDOOR_BENT_VIEW_CALLER
from ..capture import Capture, Record
from .edge_replay_witness import reduce_witness


def draw(view, eye, sequence, color_status=0):
    metadata, samples = bytearray(128), bytearray(128)
    struct.pack_into('<2I', metadata, 0, 2 if color_status == 0 else 13, color_status)
    struct.pack_into('<18f', metadata, 32, *eye, 0, 6, 0.2, *view)
    struct.pack_into('<2I', metadata, 108, 1380, sequence)
    struct.pack_into('<I', samples, 112, sequence)
    return (
        Record(112, 0, 1381, (1, 2, 3, 0, 0x76654A029AF52D66, 4), bytes(metadata)),
        Record(112, 1, 1381, (1, 2, 3, 0, 0, 5), bytes(samples)),
    )


class EdgeReplayWitnessTests(unittest.TestCase):
    def test_selects_source_view_instead_of_first_replay(self):
        view = (1, 0, 0, -2, 0, 1, 0, -3, 0, 0, 1, -4)
        other_view = (1, 0, 0, -1, *view[4:])
        camera = Record(3, 0, 1380, (0, 0, OUTDOOR_BENT_VIEW_CALLER, 0, 0, 0),
                        struct.pack('<15f68x', *view, 2, 3, 4))
        first = draw(other_view, (1, 3, 4), 8)
        matched = draw(view, (2, 3, 4), 9)
        report = reduce_witness(Capture(1381, (*first, camera, *matched)), require_typed=True)
        self.assertEqual(report['recording_sequence'], 9)
        self.assertEqual(report['color']['state'], 'zero_fallback')
        self.assertTrue(report['eye_bytes_match'])
        self.assertEqual(report['other_stock_eyes'], [(1, 3, 4)])
        with self.assertRaisesRegex(ValueError, 'do not include'):
            reduce_witness(Capture(1381, (*first, camera)), require_typed=True)

    def test_preserves_unresolved_color_and_missing_camera(self):
        rows = draw((1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0), (0, 0, 0), 8, color_status=2)
        report = reduce_witness(Capture(1381, rows))
        self.assertEqual(report['color']['state'], 'unresolved_bound_data')
        self.assertIsNone(report['eye_bytes_match'])
