from pathlib import Path
import unittest

from .headless_audit import headless_present_rows, resource_observations
from .test_headless_audit import STOCK
from .wave_ao_overlay import patch_debug
from .wave_ao_run import terminal_settings


class WaveAoTerminalTest(unittest.TestCase):
    def test_closed_mode_replaces_general_raw_option(self):
        env = terminal_settings({'NX_SNAP_RAW': '1', 'NX_NATIVE_WORLD_AO': 'record'}, 'native')
        self.assertNotIn('NX_SNAP_RAW', env)
        self.assertEqual(env['NX_NATIVE_WORLD_AO'], 'record')
        self.assertEqual(env['NX_TERMINAL_HEADLESS_CUT'], '1')
        self.assertEqual(env['NX_LIVE'], '0')
        with self.assertRaises(ValueError):
            terminal_settings({}, 'native')

    def test_dedicated_readback_preserves_pending_snapshot_guard(self):
        text = (
            '#include "platform.h"\n'
            '            log("snap_draws: %zu draws from draw %llu", live.size(), draw);\n'
            '    Snap snap;\n'
            '    static const bool raw = std::getenv("NX_SNAP_RAW") != nullptr;\n'
            '    if ((raw || world_ao) && condition) {}\n'
            'bool debug_snapshots_pending() { return !g_snaps.empty(); }\n'
        )
        result = patch_debug(text, Path('private'))
        self.assertIn('img.width == 256 && img.height == 256', result)
        self.assertIn('raw || world_ao || wave_raw', result)
        self.assertIn('return !g_snaps.empty()', result)
        self.assertIn('terminal_proof_snapshot', result)

    def test_proof_snapshot_of_alias_counts_as_a_window_reader(self):
        rows = headless_present_rows([*STOCK, 'terminal-headless present 1380 1381 501 900 0 0 0 0'], [1380])
        graph = (
            'native-feedback texture_storage 1380 100 -+0 501 900 a000 1000 a000 0',
            'native-feedback texture_storage 1380 200 -+0 502 905 a800 100 a000 0',
            'native-feedback terminal_proof_snapshot 1380 300 -+0 905 d4000001 4c 10000000100',
            'native-feedback terminal_proof_snapshot 1380 400 -+0 906 d4000002 53 10000000100',
        )
        result = resource_observations(graph, rows)
        self.assertEqual(result['upstream_proof_snapshots'], 2)
        self.assertEqual(result['window_snapshot_candidates'], 1)
        self.assertEqual(result['unresolved_proof_snapshots'], 1)


if __name__ == '__main__':
    unittest.main()
