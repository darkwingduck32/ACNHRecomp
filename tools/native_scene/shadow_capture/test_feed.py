from io import BytesIO
from struct import pack
import unittest

from .verify_feed import FRAME, HEADER, read_feed


LIGHT = pack('<3f', 0, 0, -1)
VIEW = (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0)
PROJECTION = (*VIEW, 0, 0, 0, 1)
WAVE_DRUM = (0.028, 1.1, 0.018, 1.1, 1, -685.9, 1, 9167.324)
MODEL = pack('<12f', *VIEW)


def sidecar(first=1379):
    data = bytearray(HEADER.pack(b'NST1', 3, first))
    for frame in range(first, first + 3):
        data += FRAME.pack(frame, 1, 2)
        data += LIGHT + pack('<36f', *VIEW, *PROJECTION, *WAVE_DRUM) + MODEL
    return data


class TypedShadowFeedTests(unittest.TestCase):
    def test_selects_exact_consecutive_sources(self):
        frames = read_feed(BytesIO(sidecar()))
        self.assertEqual([frame.id for frame in frames], [1379, 1380, 1381])
        self.assertEqual(frames[0].models, (MODEL,))
        self.assertEqual(frames[2].enrolled, 2)
        self.assertEqual(frames[2].frame_inputs, pack('<36f', *VIEW, *PROJECTION, *WAVE_DRUM))

    def test_rejects_corrupt_or_trailing_rows(self):
        data = sidecar()
        bad_id = data.copy()
        bad_id[HEADER.size] ^= 1
        bad_count = data.copy()
        bad_count[HEADER.size + 8] = 3
        invalid_light = data.copy()
        invalid_light[HEADER.size + FRAME.size:HEADER.size + FRAME.size + 12] = pack('<3f', 0, -1, 0)
        for invalid in (data[:-1], data + b'!', bad_id, bad_count, invalid_light):
            with self.subTest():
                with self.assertRaises(ValueError):
                    read_feed(BytesIO(invalid))
