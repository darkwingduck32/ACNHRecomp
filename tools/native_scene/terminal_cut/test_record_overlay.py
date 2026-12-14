import unittest

from . import record_overlay
from . import record_audit


class TerminalRecordingTests(unittest.TestCase):
    def test_intercepts_only_the_pinned_guest_call(self):
        source = '''#include <nx/runtime.h>
void main_03849E90(nx::CPU& NX_RESTRICT c) {
    { uint64_t t = x8; x30 = NXB + 0x384a3dcull; { nx::call(c, t); } } // blr x8
    { uint64_t t = x8; x30 = NXB + 0x384a400ull; { nx::call(c, t); } } // blr x8
}
'''
        patched = record_overlay.patch_guest(source)
        self.assertIn('0x384a3dcull; { nx::call(c, t);', patched)
        self.assertIn('0x384a400ull; { if (!nx::nvn::record_native_terminal(c, t)) nx::call(c, t);', patched)
        self.assertEqual(patched.count('record_native_terminal(c, t)'), 1)
        with self.assertRaises(ValueError):
            record_overlay.patch_guest(source.replace('03849E90', '03849E94'))

    def test_decodes_the_terminal_marker_through_the_stock_draw_path(self):
        anchor = 'void replay_cmd(VkCommandBuffer& cb, Targets& st, const Cmd& c, const CmdList& list) {'
        patched = record_overlay.patch_replay(f'#include "nvn_vk.h"\n{anchor}\n    switch (c.op) {{\n')
        self.assertIn('if (c.op == terminal_record_marker::op)', patched)
        self.assertIn('draw_command(cb, draw, list, st);', patched)
        self.assertLess(patched.index('draw_command(cb, draw, list, st);'), patched.index('switch (c.op)'))

    def test_only_an_admitted_marker_can_skip_physical_issue(self):
        lines = [
            'native scene channel frame 1381 sent',
            'terminal-witness counter 1382 600 700',
            'terminal-record marker 1382 600 22 1 50',
            'terminal-record replay 1382 1382 600 22 1 51 1',
            'terminal-witness replay 1382 1382 384a400 600 22 501 900 8000 800 f 0 0',
            'terminal-cut 1382 skip 1381 qualified',
        ]
        decision = [{'replay_frame': 1382, 'outcome': 'skip'}]
        result = record_audit.audit(lines, decision, [1382], enabled=True)
        self.assertEqual(len(result), 1)
        self.assertEqual((result[0]['replay_frame'], result[0]['outcome']), (1382, 'skip'))
        for index, changed in ((0, 'native scene channel frame 1380 sent'),
                               (3, 'terminal-record replay 1382 1382 600 22 1 51 0'),
                               (3, 'terminal-record replay 1382 1382 600 23 1 51 1'),
                               (5, 'terminal-cut 1382 stock 1381 record')):
            altered = lines.copy()
            altered[index] = changed
            with self.subTest(changed=changed), self.assertRaises(ValueError):
                record_audit.audit(altered, decision, [1382], enabled=True)
        fallback = lines.copy()
        fallback[3] = 'terminal-record replay 1382 1382 600 22 1 51 0'
        fallback[5] = 'terminal-cut 1382 stock 1381 record'
        stock = record_audit.audit(fallback, [{'replay_frame': 1382, 'outcome': 'stock'}], [1382], enabled=True)
        self.assertFalse(stock[0]['admitted'])
        self.assertEqual(stock[0]['outcome'], 'stock')
        with self.assertRaises(ValueError):
            record_audit.audit(lines, decision, [1382], enabled=False)
