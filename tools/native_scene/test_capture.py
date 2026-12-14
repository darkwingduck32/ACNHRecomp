"""Validate the private reference capture envelope before using any row."""
from pathlib import Path
from struct import pack
from tempfile import TemporaryDirectory
import unittest

from capture import read_capture


class CaptureTests(unittest.TestCase):
    def read_blob(self, content):
        with TemporaryDirectory() as directory:
            path = Path(directory) / 'raw.bin'
            path.write_bytes(content)
            return read_capture(path)

    def test_one_camera_record(self):
        header = pack('<5Q', 0x31574152534e, 192, 1680, 1, 0)
        row = pack('<II7Q', 3, 0, 1680, 1, 2, 3, 0, 0, 0) + pack('<32f', *range(32))
        result = self.read_blob(header + row)
        self.assertEqual(result.frame, 1680)
        self.assertEqual(result.rows[0].kind, 3)
        self.assertEqual(result.rows[0].fields[:3], (1, 2, 3))
        self.assertEqual(result.rows[0].floats(3, 3), (3, 4, 5))

    def test_truncated_capture_is_rejected(self):
        header = pack('<5Q', 0x31574152534e, 192, 1680, 1, 0)
        with self.assertRaisesRegex(ValueError, 'capture size'):
            self.read_blob(header + bytes(191))

    def test_overflowed_capture_is_rejected(self):
        with self.assertRaisesRegex(ValueError, 'dropped'):
            self.read_blob(pack('<5Q', 0x31574152534e, 192, 1680, 0, 1))


if __name__ == '__main__':
    unittest.main()
