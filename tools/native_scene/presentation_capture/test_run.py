import os
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

from tools.native_scene.presentation_capture.deadlines import (GPU_TIME_UNAVAILABLE, PRESENT_STAGE_GPU_ROW,
                                                              PRESENT_STAGE_HEADER, PRESENT_STAGE_ROW,
                                                              PRESENT_STAGE_SHADOW_HEADER, PRESENT_STAGE_SHADOW_ROW,
                                                              SOURCE_ROW, VIEWER_ROW, summarize,
                                                              summarize_present_stages)
from tools.native_scene.presentation_capture.play import source_environment
from tools.native_scene.presentation_capture.run import validate_present, verify_scene_channel


class PresentationChronologyTests(unittest.TestCase):
    def test_managed_session_replaces_inherited_benchmark_modes(self):
        inherited = {'NX_INPUT': '120:A', 'NX_NATIVE_SCENE_LIVE_LIBRARY': 'old.dll',
                     'nx_native_scene_takeover_after': '120', 'NX_MUTE': '1'}
        with patch.dict(os.environ, inherited):
            env = source_environment(Path('session'), Path('run'), {'terrain_fingerprint': 'paired'},
                                     'play-test', mute=False, deadlines=True)
        self.assertTrue(all(name not in env for name in inherited))
        self.assertEqual(env['NX_NATIVE_SCENE_TAKEOVER_AFTER'], '0')
        self.assertEqual(env['NX_NATIVE_SCENE_NO_HANDLES'], '1')
        self.assertEqual(env['NX_NATIVE_SCENE_ACCOUNT_ONLY'], '1')
        self.assertEqual(env['NX_NATIVE_SCENE_DEADLINES'], '1')

    def test_deadline_slack_uses_pacer_and_counts_unpresented_frames(self):
        with TemporaryDirectory() as directory:
            source = Path(directory) / 'source.bin'
            viewer = Path(directory) / 'viewer.bin'
            source_rows = ((10, 33, 100, 95, 100), (11, 33, 133, 128, 133),
                           (12, 33, 166, 161, 166), (13, 33, 199, 180, 199))
            viewer_rows = ((11, 127, 135), (13, 175, 191))
            source.write_bytes(b''.join(SOURCE_ROW.pack(frame, *(t * 1_000_000 for t in stamps))
                                         for frame, *stamps in source_rows))
            viewer.write_bytes(b''.join(VIEWER_ROW.pack(frame, *(t * 1_000_000 for t in stamps))
                                         for frame, *stamps in viewer_rows))
            report = summarize(source, viewer, 11, 13)
            self.assertEqual(report['frame_time']['p99_ms'], 33)
            self.assertEqual(report['viewer_frame_interval']['p99_ms'], 56)
            self.assertEqual(report['viewer_frame_interval_samples'], 1)
            self.assertEqual(report['viewer_receive_offset']['p99_ms'], 27)
            self.assertEqual(report['pipeline_deadline_slack']['p01_ms'], -2)
            self.assertEqual(report['pipeline_deadline_slack']['p99_ms'], 8)
            self.assertEqual(report['pipeline_deadline_slack']['p99_deficit_ms'], 2)
            self.assertEqual(report['source_deadline_slack']['missed_frames'], 0)
            self.assertEqual(report['missing_viewer_frames'], [12])
            self.assertEqual(report['missed_or_missing_frames'], 2)

            first_frame = summarize(source, viewer, 11, 11)
            self.assertIsNone(first_frame['viewer_frame_interval'])
            self.assertEqual(first_frame['viewer_frame_interval_samples'], 0)

    def test_external_channel_reports_dropped_updates_and_rejects_in_player_presentation(self):
        with TemporaryDirectory() as directory:
            case = Path(directory)
            log = case / 'stdout.log'
            rows = ('native scene channel frame 1378 sent\n'
                    'native scene channel frame 1379 busy\n'
                    'native scene channel frame 1380 sent\n'
                    'native scene channel complete 1380\n')
            log.write_text(rows, encoding='utf-8')
            self.assertEqual(verify_scene_channel(case, range(1378, 1381)),
                             dict(first=1378, last=1380, sent=2, busy=1, first_sent=1378, last_sent=1380))
            log.write_text(rows + 'native scene presented frame 1378 as 1380\n', encoding='utf-8')
            with self.assertRaisesRegex(ValueError, 'independently'):
                verify_scene_channel(case, range(1378, 1381))
            log.write_text(rows.replace('complete 1380', 'complete 1379'), encoding='utf-8')
            with self.assertRaisesRegex(ValueError, 'selected source range'):
                verify_scene_channel(case, range(1378, 1381))

    def test_stage_trace_distinguishes_gpu_execution_from_host_wait(self):
        with TemporaryDirectory() as directory:
            source = Path(directory) / 'source.bin'
            stages = Path(directory) / 'stages.bin'
            source.write_bytes(SOURCE_ROW.pack(11, 33, 133, 128, 133) + SOURCE_ROW.pack(12, 33, 166, 161, 166))
            first = (11, 117, 117, 118, 119, 123, 124, 125, 135)
            second = (12, 150, 150, 151, 152, 156, 157, 158, 164)
            stages.write_bytes(PRESENT_STAGE_HEADER + PRESENT_STAGE_GPU_ROW.pack(*first, 4) +
                               PRESENT_STAGE_GPU_ROW.pack(*second, GPU_TIME_UNAVAILABLE))
            report = summarize_present_stages(source, stages, 11, 12)
            self.assertEqual(report['frames'], 2)
            self.assertEqual(report['gpu_samples'], 1)
            self.assertEqual(report['late_gpu_render_time']['p99_ms'], 4e-6)
            self.assertEqual(report['late_durations']['completion_wait']['p99_ms'], 10e-6)
            self.assertEqual(report['longest_stage_on_late_frames'], {'completion_wait': 1})
            self.assertIsNone(report['gpu_shadow_casters_time'])
            stages.write_bytes(PRESENT_STAGE_SHADOW_HEADER + PRESENT_STAGE_SHADOW_ROW.pack(*first, 4, 2) +
                               PRESENT_STAGE_SHADOW_ROW.pack(*second, 9, GPU_TIME_UNAVAILABLE))
            report = summarize_present_stages(source, stages, 11, 12)
            self.assertEqual(report['gpu_samples'], 2)
            self.assertEqual(report['gpu_shadow_samples'], 1)
            self.assertEqual(report['late_gpu_shadow_casters_time']['p99_ms'], 2e-6)
            stages.write_bytes(PRESENT_STAGE_ROW.pack(*first))
            self.assertIsNone(summarize_present_stages(source, stages, 11, 11)['gpu_render_time'])

    def test_mouth_profile_requires_one_extra_part_without_extra_palette_matrices(self):
        with TemporaryDirectory() as directory:
            case = Path(directory)
            log = case / 'stdout.log'
            rows = [f'native scene presented frame {source} as {source + 1}\n'
                    f'native scene live player: frame {source} instances 5 matrices 59\n'
                    for source in range(1379, 1382)]
            log.write_text(''.join(rows), encoding='utf-8')
            validate_present(case, 1380, None, resident=True, mouth_base=True)
            with self.assertRaisesRegex(ValueError, 'resident parts'):
                validate_present(case, 1380, None, resident=True)
            log.write_text(''.join(rows).replace('1380 instances 5', '1380 instances 4'), encoding='utf-8')
            with self.assertRaisesRegex(ValueError, 'resident parts'):
                validate_present(case, 1380, None, resident=True, mouth_base=True)

    def test_eye_profile_reports_confirmed_slots_and_requires_59_matrices(self):
        with TemporaryDirectory() as directory:
            case = Path(directory)
            log = case / 'stdout.log'
            slots = range(1379, 1382)
            rows = [f'native scene presented frame {source} as {source + 1}\n'
                    f'native scene live player: frame {source} instances {parts} matrices 59\n'
                    for source, parts in zip(slots, (5, 6, 5), strict=True)]
            log.write_text(''.join(rows), encoding='utf-8')
            self.assertEqual(validate_present(case, 1380, None, resident=True, mouth_base=True, eye_base=True)[1],
                             {1379: False, 1380: True, 1381: False})
            log.write_text(''.join(rows).replace('6 matrices 59', '6 matrices 60'), encoding='utf-8')
            with self.assertRaisesRegex(ValueError, '59 matrices'):
                validate_present(case, 1380, None, resident=True, mouth_base=True, eye_base=True)

    def test_early_presentation_checks_the_recorded_source_and_replay_slots(self):
        with TemporaryDirectory() as directory:
            case = Path(directory)
            image = case / '1382.ppm'
            image.write_bytes(b'captured source')
            log = case / 'stdout.log'
            rows = [f'native scene prepared before replay frame {source + 1} from {source}\n'
                    f'native scene presented frame {source} as {source + 2}\n'
                    for source in range(1379, 1382)]
            log.write_text(''.join(rows), encoding='utf-8')
            validate_present(case, 1380, image, early=True)
            log.write_text(''.join(rows).replace('1381 from 1380', '1381 from 1381'), encoding='utf-8')
            with self.assertRaisesRegex(ValueError, 'before replay'):
                validate_present(case, 1380, image, early=True)
