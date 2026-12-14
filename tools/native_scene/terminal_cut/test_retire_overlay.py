import unittest

from . import retire_overlay


class TerminalRetireOverlayTests(unittest.TestCase):
    def test_retirement_returns_before_stock_draw_setup(self):
        replay = ('extern void unused();\n'
                  'void replay_cmd(VkCommandBuffer& cb, Targets& st, const Cmd& c, const CmdList& list) {\n'
                  '    if (c.op == terminal_record_marker::op) {\n'
                  '        draw_command(cb, draw, list, st);\n'
                  '        return;\n    }\n}')
        result = retire_overlay.patch_replay(replay)
        self.assertIn('if (admit && try_retire_terminal_draw(cb, st, draw)) return;', result)
        self.assertLess(result.index('if (admit && try_retire_terminal_draw'),
                        result.index('draw_command(cb, draw, list, st);'))

    def test_retirement_proof_requires_a_distinct_success_row(self):
        decisions = [{'replay_frame': 1381, 'outcome': 'stock'}, {'replay_frame': 1382, 'outcome': 'skip'}]
        recording = [{'replay_frame': 1382, 'admitted': True, 'outcome': 'skip'}]
        trace = ['terminal-stock-setup 1381', 'terminal-retire 1382 501 900']
        surface = [{'replay_frame': 1382, 'guest_texture': '0x501', 'image': '0x900'}]
        rows = retire_overlay.verify_retirement(trace, decisions, recording, surface, enabled=True)
        self.assertEqual([row['replay_frame'] for row in rows], [1382])
        for lines, enabled in (([], True), (trace, False), (['terminal-retire 1382 502 900'], True),
                               (trace + ['terminal-stock-setup 1382'], True), (trace[1:], True)):
            with self.subTest(lines=lines, enabled=enabled), self.assertRaises(ValueError):
                retire_overlay.verify_retirement(lines, decisions, recording, surface, enabled=enabled)
