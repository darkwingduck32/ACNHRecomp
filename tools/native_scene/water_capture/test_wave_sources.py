from dataclasses import replace
from struct import pack
import unittest

from tools.native_scene.capture import Capture, Record
from tools.native_scene.water_capture.verify_wave import HEIGHT, NORMAL, STAGES, VERTEX
from tools.native_scene.water_capture.wave_sources import CONSUMER_SITES, QUAD, SOURCE_SITES, joined_sources


class WaveSourceTests(unittest.TestCase):
    def setUp(self):
        self.frame = 1380
        self.values = tuple((0.00390625, 0.00390625, phase, 0.5, 1.0, 1.0, .25, .25) for phase in (0, 1))
        self.rows = []
        self.log = []
        for phase, tag in enumerate((HEIGHT, NORMAL)):
            source = Record(23, phase, self.frame, (10, 11, 12 + phase, 64, SOURCE_SITES[phase], 0),
                            b''.join(pack('<4f', *vertex) for vertex in sorted(QUAD)))
            draw = Record(24, phase, self.frame, (10, 11, 20, 1, 4, CONSUMER_SITES[phase]), b'')
            self.rows.extend((source, draw))
            self.log.append(f'river-wave origin {VERTEX} {STAGES[tag]} {CONSUMER_SITES[phase] + 4:x} 1380 b 5')

    def verify(self):
        return joined_sources(Capture(self.frame, tuple(self.rows)), '\n'.join(self.log), self.values)

    def test_exact_source_order_and_origin(self):
        info = self.verify()
        self.assertEqual((info['source'], info['replay']), (1380, 1381))
        self.assertEqual([stage['vertex_buffer'] for stage in info['stages']], ['0xc', '0xd'])
        self.rows[2], self.rows[3] = self.rows[3], self.rows[2]
        with self.assertRaisesRegex(ValueError, 'source was recorded after'):
            self.verify()

    def test_wrong_owner_and_mismatched_vertices_reject(self):
        source = self.rows[0]
        self.rows[0] = replace(source, fields=(99, *source.fields[1:]))
        with self.assertRaisesRegex(ValueError, 'inconsistent typed source'):
            self.verify()
        self.rows[0] = replace(source, words=bytes(len(source.words)))
        with self.assertRaisesRegex(ValueError, 'unexpected interleaved'):
            self.verify()

    def test_missing_origin_rejects(self):
        self.log.pop()
        with self.assertRaisesRegex(ValueError, 'exact recorded origin'):
            self.verify()
