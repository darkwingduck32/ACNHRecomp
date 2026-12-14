import unittest

if __package__:
    from .compare import compare
    from .test_report import row
else:
    from compare import compare
    from test_report import row


def capture(base, first, second, *, depth_format=126, include_digest=True):
    return [
        row('render_target', 2, a=base + 3, b=base + 4, c=97, e=256 << 32 | 128),
        row('render_target', 3, a=base + 5, b=base + 6, c=depth_format, d=1, e=1280 << 32 | 720),
        row('graphics_read', 4, a=0xD, b=2 << 32 | 3, c=base + 4, d=base + 6, e=1, f=1),
        row('compute_sample', 5, a=0xA, b=0, c=base + 5, d=base + 6, e=depth_format),
        row('compute_target', 6, a=base + 20, b=32, d=0xA, e=1, f=base + 7),
        row('compute_writeback', 7, a=base + 20, b=16, c=3, d=4, e=base + 7),
        row('compute_writeback', 9, a=base + 36, b=16, c=3, d=4, e=base + 7),
    ] + ([row('compute_writeback_digest', 8, a=base + 20, b=16, c=3, d=first, e=base + 7, f=4),
          row('compute_writeback_digest', 10, a=base + 36, b=16, c=3, d=second, e=base + 7, f=4)]
         if include_digest else [])


class ContentComparison(unittest.TestCase):
    def test_only_stable_stock_content_counts_as_matching(self):
        report = compare([capture(0x100, 0x11, 0x22), capture(0x200, 0x11, 0x33), capture(0x300, 0x11, 0x44)],
                         1380, 1380)
        self.assertEqual(report['stable_stock_writeback_ranges'], 1)
        self.assertEqual(report['matching_cut_writeback_ranges'], 1)
        self.assertEqual(len(report['ranges_without_stable_stock_content']), 1)
        self.assertTrue(report['resource_paths']['graphics_ancestors']['cut_matches_stock'])

    def test_stable_digest_changes_and_resource_view_changes_are_visible(self):
        report = compare([capture(0x100, 0x11, 0x22), capture(0x200, 0x11, 0x22),
                          capture(0x300, 0x99, 0x22, depth_format=124)], 1380, 1380)
        self.assertEqual(len(report['mismatched_stable_ranges']), 1)
        self.assertEqual(report['stable_stock_writeback_ranges'], 2)
        self.assertEqual(report['matching_cut_writeback_ranges'], 1)
        self.assertFalse(report['resource_paths']['compute_samples']['cut_matches_stock'])

    def test_missing_opt_in_digest_blocks_a_content_claim(self):
        with self.assertRaisesRegex(ValueError, 'unique writeback digest'):
            compare([capture(0x100, 1, 2, include_digest=False)] * 3, 1380, 1380)


if __name__ == '__main__':
    unittest.main()
