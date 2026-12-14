from struct import pack
import unittest

from tools.native_scene.capture import Capture, Record
from tools.native_scene.reference_capture.verify_live import with_authored_drum
from tools.native_scene.reference_capture.drum_overlay import add_observation


class DrumOverlayTests(unittest.TestCase):
    def test_adds_manager_observation_inside_the_existing_pass(self):
        source = (
            '#include "native_capture.h"\n'
            'void main_039052E0(nx::CPU& NX_RESTRICT c) {\n'
            '    native_capture::Pass native_pass(c,NXB);\n'
            '}\n'
        )
        result = add_observation(source)
        self.assertIn('#include "native_drum_capture.h"\n', result)
        self.assertIn('    native_capture::Pass native_pass(c,NXB);\n'
                      '    native_capture::observe_drum(c,NXB);\n', result)

    def test_rejects_missing_or_duplicate_pass_anchor(self):
        with self.assertRaises(ValueError):
            add_observation('no pass')
        with self.assertRaises(ValueError):
            add_observation('native_capture::Pass native_pass(c,NXB);\n' * 2)

    def test_raw_check_derives_matching_frame_from_the_local_asset(self):
        def source(frame, offset):
            words = bytes(16) + pack('<4f', 1, offset, 1, 9167.32421875) + bytes(96)
            return Record(51, 1, frame, (1, 2, 0x39052E0, 4, 0, 0), words)

        original = Capture(1380, (source(1379, -600), source(1380, -680), source(1381, -700)))
        wave = pack('<4f', 0, 1, 0, 2)
        result = with_authored_drum(original, wave)
        self.assertEqual(result.rows[:-1], original.rows)
        self.assertEqual(result.rows[-1].frame, 1380)
        self.assertEqual(result.rows[-1].subtype, 1)
        self.assertEqual(result.rows[-1].floats(0, 8), (0, 1, 0, 2, 1, -680, 1, 9167.32421875))
        with self.assertRaisesRegex(ValueError, 'consistent same-frame'):
            with_authored_drum(Capture(1383, original.rows), wave)


if __name__ == '__main__':
    unittest.main()
