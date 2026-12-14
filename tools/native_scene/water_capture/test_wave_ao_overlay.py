import unittest

from .wave_ao_overlay import ROOT, compose_draw, compose_readback, merge_headers, compose_replay


class WaveAoCompositionTest(unittest.TestCase):
    def test_duplicate_header_requires_the_proven_superset(self):
        ao, wave = b'ao', b'wave'
        with self.assertRaisesRegex(ValueError, 'native_capture.h'):
            merge_headers({'native_capture.h': ao}, {'native_capture.h': wave})
        self.assertEqual(merge_headers({'common.h': ao}, {'common.h': ao}), {'common.h': ao})

    def test_verified_private_overlay_composition_preserves_both_routes(self):
        private = ROOT / 'private'
        ao = private / 'native-world-ao/gaussian-native-overlay'
        wave = private / 'native-water-material/wave-marker-overlay-v3'
        units = (ao / 'nvn_draw.cpp', ao / 'nvn_replay.cpp', ao / 'nvn_debug.cpp', wave / 'nvn_draw.cpp')
        if not all(path.is_file() for path in units):
            self.skipTest('Verified private parent overlays are absent')
        stock_draw, replay, debug, water_draw = (path.read_text(encoding='utf-8') for path in units)
        draw = compose_draw(stock_draw, water_draw)
        replay = compose_replay(replay)
        readback = compose_readback(debug)

        self.assertLess(draw.index('wave_command_marker::tagged(c)'), draw.index('native_ao::try_splice('))
        self.assertEqual(draw.count('wave_command_marker::issue(c, native)'), 1)
        self.assertEqual(draw.count('const auto wave_witness = wave_before(cb, t, vs, fs);'), 1)
        self.assertEqual(draw.count('native_ao::try_gaussian(cb, t, c, vs, fs, vp, sc)'), 1)
        self.assertLess(replay.index('c.op == wave_command_marker::op'), replay.index('native_ao::prepare_recorded('))
        self.assertIn('native_ao::observe_expansion', replay)
        self.assertIn('img.format == VK_FORMAT_R16_SFLOAT', readback)
        self.assertIn('world_ao && img.format == VK_FORMAT_D32_SFLOAT', readback)
        self.assertIn('snap.raw_format == VK_FORMAT_R16_SFLOAT ? 2 :', readback)
