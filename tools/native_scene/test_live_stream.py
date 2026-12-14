from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from tools.native_scene.reference_capture.run import LiveStats, live_frames_complete


def stat_row(frame, mesh_count=177):
    return f'{frame}\t1280\t720\t{mesh_count}\t8\t3\t4\t16\t0.1\t0.2\n'


class LiveStreamTests(unittest.TestCase):
    def test_stats_require_every_complete_row_without_images(self):
        with TemporaryDirectory() as directory:
            folder = Path(directory)
            report = folder / 'native_scene_live.tsv'
            expected = range(201, 204)
            stats = LiveStats(folder, expected, 177)
            self.assertFalse(stats.complete())
            report.write_text(stat_row(201) + stat_row(202) + stat_row(203).rstrip('\n'), encoding='utf-8')
            self.assertFalse(stats.complete())
            with report.open('ab') as output:
                output.write(b'\n')
            self.assertTrue(stats.complete())
            self.assertTrue(stats.complete())
            self.assertFalse(live_frames_complete(folder, expected, 177))
            for frame in expected:
                (folder / f'frame_{frame:020d}.ppm').touch()
            self.assertTrue(live_frames_complete(folder, expected, 177))

    def test_stats_reject_skipped_duplicate_extra_and_incorrect_frames(self):
        with TemporaryDirectory() as directory:
            folder = Path(directory)
            report = folder / 'native_scene_live.tsv'
            expected = range(201, 204)
            for rows in ((201, 203), (201, 201), (200, 201), (201, 202, 203, 204)):
                with self.subTest(rows=rows), self.assertRaises(ValueError):
                    report.write_text(''.join(map(stat_row, rows)), encoding='utf-8')
                    LiveStats(folder, expected, 177).complete()
            report.write_text(stat_row(201, 1), encoding='utf-8')
            with self.assertRaisesRegex(ValueError, 'resident mesh count'):
                LiveStats(folder, expected, 177).complete()

    def test_worker_error_ends_the_stats_wait(self):
        with TemporaryDirectory() as directory:
            folder = Path(directory)
            (folder / 'native_scene_live.tsv').write_text('# error\tGPU unavailable\n', encoding='utf-8')
            with self.assertRaisesRegex(RuntimeError, 'GPU unavailable'):
                LiveStats(folder, range(201, 204)).complete()
