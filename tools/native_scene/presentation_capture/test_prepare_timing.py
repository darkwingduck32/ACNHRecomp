import unittest

from tools.native_scene.presentation_capture.prepare_timing import summarize_preparation


class PrepareTimingTests(unittest.TestCase):
    def test_tracks_publication_and_excludes_startup_from_preparation_stats(self):
        timings = summarize_preparation([
            'native scene prepare timing 14 15 1 1000001 11000001',
            'native scene prepare timing 15 16 12000000 15000000 15200000',
        ], range(14, 16), early=True)
        self.assertEqual(timings['first_ms'], 10)
        self.assertEqual(timings['publication_wait_ms']['median'], 2)
        self.assertEqual(timings['preparation_ms']['p95'], .2)

    def test_rejects_mismatching_slot(self):
        with self.assertRaisesRegex(ValueError, 'order or time'):
            summarize_preparation(['native scene prepare timing 14 14 1 2 3'], range(14, 15), early=True)
