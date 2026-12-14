from configparser import ConfigParser
import unittest

from .headless_audit import ORDERED_FLAGS, audit, decisions, headless_present_rows, resource_observations, source_at_issue
from .overlay import patch_headless_vk


def shell_options(extra=''):
    flags = ' '.join(f'{flag}=0' for flag in ORDERED_FLAGS)
    return f'config: environment: NX_HEADLESS=1 NX_NATIVE_SCENE_CHANNEL=foo {flags} {extra}'


CHANNEL = dict(first=1380, last=1382, sent=3, busy=0, first_sent=1380, last_sent=1382, channel='foo', headless_source=True)
VIEWER = dict(IDs=[1380, 1381, 1382], viewed=3)
STOCK = (
    'terminal-witness acquire 1380 37b92cc 50 1 501',
    'terminal-witness counter 1380 600 700',
    'terminal-witness replay 1380 1380 384a400 600 22 501 900 8000 800 f 0 0',
    'terminal-witness queue 1380 3b0ef4c 50 1 501',
    'terminal-witness present-input 1380 501 a000 900 1',
)


class HeadlessTerminalAuditTests(unittest.TestCase):
    def test_external_success_cannot_authorize_stock_cut(self):
        settings = ConfigParser()
        settings.read_string('[video]\nframe_gen = off\n')
        result = audit([shell_options('NX_LIVE=1')], CHANNEL, VIEWER, settings)
        self.assertEqual(result['viewer_presents'], 3)
        self.assertFalse(result['terminal_draw_cut_enabled'])
        self.assertTrue(any('dump_frames' in blocker for blocker in result['blockers']))
        self.assertTrue(any('frame generation' in blocker for blocker in result['blockers']))

    def test_headless_image_identity_and_alias(self):
        present = 'terminal-headless present 1380 1381 501 900 0 0 0 0'
        rows = headless_present_rows([*STOCK, present], [1380])
        self.assertFalse(rows[0]['dump_due'])
        with self.assertRaises(ValueError):
            headless_present_rows([*STOCK, present.replace('501 900', '502 900')], [1380])
        graph = (
            'native-feedback texture_storage 1380 100 -+0 501 900 a000 1000 a000 0',
            'native-feedback texture_storage 1380 200 -+0 502 905 a800 100 a000 0',
            'native-feedback graphics_read 1380 300 -+0 12 1 905 3 0 0',
            'native-feedback terminal_copy_source 1381 400 -+0 502 905 a800 100 a000 501',
            'native-feedback terminal_storage_image 1381 500 -+0 502 905 b800 100 b000 1',
        )
        result = resource_observations(graph, rows)
        self.assertEqual(result['graphic_samples'], 1)
        self.assertEqual(result['texture_copy_candidates'], 1)
        self.assertEqual(result['storage_image_candidates'], 0)

    def test_dumper_state_is_observed_after_the_single_poll(self):
        source = '    bool due = frame_dump_due(presents);\n    if (!due && !every) return;'
        generated = patch_headless_vk(source)
        self.assertEqual(generated.count('frame_dump_due(presents)'), 1)
        self.assertLess(generated.index('frame_dump_due(presents)'), generated.index('terminal-headless present'))

    def test_records_exact_source_publication_at_issue(self):
        lines = ['native scene channel frame 1379 sent', *STOCK,
                 'terminal-witness counter 1381 600 700', 'native scene channel frame 1380 sent',
                 'terminal-witness replay 1381 ignored', 'terminal-witness counter 1382 600 700',
                 'terminal-witness replay 1382 ignored', 'native scene channel frame 1381 sent']
        result = source_at_issue(lines, [1380, 1381, 1382])
        self.assertEqual([(row['expected_source'], row['published_before_opening_counter'],
                           row['published_before_issue']) for row in result],
                         [(1379, True, True), (1380, False, True), (1381, False, False)])
        with self.assertRaisesRegex(ValueError, 'opening counter'):
            source_at_issue([line for line in lines if not line.startswith('terminal-witness counter 1382 ')], [1382])

    def test_decisions_require_an_explicit_window_and_exact_predecessor(self):
        outcomes = ['terminal-cut 1380 skip 1379 qualified', 'terminal-cut 1381 stock 1380 acquisition']
        result = decisions(outcomes, range(1380, 1382), '1')
        self.assertEqual([row['outcome'] for row in result], ['skip', 'stock'])
        for requested, expected in (('0', range(1380, 1382)), ('1', range(1380, 1381)),
                                    ('force-stock', range(1380, 1382))):
            with self.assertRaises(ValueError):
                decisions(outcomes, expected, requested)
        with self.assertRaises(ValueError):
            decisions([outcomes[0].replace('1379', '1378')], [1380], '1')
