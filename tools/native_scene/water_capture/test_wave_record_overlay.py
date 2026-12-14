import unittest

from .wave_record_overlay import patch_guest, patch_replay, patch_state
from .verify_wave_record import verify


class WaveRecordOverlayTest(unittest.TestCase):
    def test_only_two_forwarders_are_replaced(self):
        guest = '''void main_014C8D90(nx::CPU& NX_RESTRICT c) {
    x30 = NXB + 0x14ca198ull; nx::call(c, t); // blr x8
    x30 = NXB + 0x14ca5acull; nx::call(c, t); // blr x8
}
    x30 = NXB + 0x14bd924ull; nx::call(c, t); // blr x8
'''
        result = patch_guest(guest)
        self.assertEqual(result.count('if (!nx::nvn::record_native_wave(c, t)) nx::call(c, t);'), 2)
        self.assertIn('0x14bd924ull; nx::call(c, t);', result)
        with self.assertRaises(ValueError):
            patch_guest(guest.replace('0x14ca198ull', '0x14ca190ull'))

    def test_existing_record_and_replay_hooks_survive(self):
        state = '#include "nvn.h"\nvoid witness();\nuint64_t recorded_draws() { return g_recorded_draws; }\n'
        replay = '#include "nvn_vk.h"\nvoid replay_cmd(VkCommandBuffer& cb, Targets& st, const Cmd& c, const CmdList& list) {\n    witness();\n}\n'
        self.assertIn('void witness();', patch_state(state))
        patched = patch_replay(replay)
        self.assertIn('draw_call(cb, st, c.n, true, c);', patched)
        self.assertIn('draw_command(cb, stock, list, st);', patched)
        self.assertIn('    witness();', patched)

    def test_forced_stock_requires_two_physical_replay_observations(self):
        rows = [
            'river-wave marker record 1380 14ca198 6a00fffa00 700',
            'river-wave marker record 1380 14ca5ac 6a00fffa00 701',
            'river-wave marker issue 1380 1381 14ca198 stock',
            'river-wave marker issue 1380 1381 14ca5ac stock',
        ]
        summary = verify(rows, 1380, 'stock')
        self.assertEqual(summary['draw_hle_omissions'], 2)
        self.assertEqual(summary['stock_draws'], 2)
        with self.assertRaises(ValueError):
            verify(rows[:-1], 1380, 'stock')
        with self.assertRaises(ValueError):
            verify(rows, 1380, 'native')
