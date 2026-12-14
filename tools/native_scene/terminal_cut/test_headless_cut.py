import unittest

from . import headless_cut_overlay as cut


class HeadlessCutTest(unittest.TestCase):
    def test_original_issue_remains_the_fallback(self):
        rendered = cut.patch_draw(
            '#include "nvn_draw_state.h"\nvoid draw_issue(VkCommandBuffer cb,\n'
            f'        {cut.STOCK_ISSUE}\n')
        self.assertEqual(rendered.count('p_vkCmdDrawIndexed'), 1)
        self.assertIn('if (emit && !terminal_cut_issue(t, c, vs, fs, vp, sc))', rendered)
        self.assertLess(rendered.index('headless_cut_issue.inc'), rendered.index('void draw_issue'))

    def test_publisher_receipt_follows_success(self):
        rendered = cut.patch_publisher('#pragma once\n' + cut.PUBLISH + '\n')
        self.assertLess(rendered.index(cut.PUBLISH), rendered.index('if (sent)'))
        self.assertIn('note_sent(frame.id, digest);', rendered)

    def test_rejects_changed_sources(self):
        for patch in (cut.patch_publisher, cut.patch_draw, cut.patch_queue, cut.patch_debug):
            with self.subTest(patch=patch.__name__), self.assertRaises(ValueError):
                patch('// different input')


if __name__ == '__main__':
    unittest.main()
