import unittest

from tools.native_scene.presentation_capture.accounting_overlay import route
from tools.native_scene.presentation_capture.exclusive_overlay import (
    patch_auxiliary_scene_passes, patch_depth_traversal, patch_scene_pass,
)
from tools.native_scene.presentation_capture.exclusive_run import verify_launch_isolation
from tools.native_scene.presentation_capture.terrain_staging import patch_terrain_enqueue


class GuestScenePassOverlayTest(unittest.TestCase):
    def test_trial_follows_native_publication_and_precedes_guest_work(self):
        source = ('void main_039052E0(nx::CPU& NX_RESTRICT c) {\n'
                  '    native_capture::live::FramePublication native_frame(c,NXB);\n'
                  '    guest_work(c);\n}\n')
        patched = patch_scene_pass(source)
        self.assertLess(patched.index('FramePublication native_frame'), patched.index('GuestScenePassTrial'))
        self.assertLess(patched.index('if (trial.skipped()) return;'), patched.index('guest_work(c)'))
        self.assertIn('native_frame.published && c.x[30] == NXB + 0x386d430ull && c.x[2] == 0', patched)
        with self.assertRaises(ValueError):
            patch_scene_pass(source.replace('039052E0', '039052E4'))

    def test_auxiliary_trials_pin_each_leaf_to_its_dispatch_return_site(self):
        stages = (
            ('03906360', '386d430', 5),
            ('03906A20', '386d430', 7),
            ('039073C0', '38a69b8', 9),
        )
        source = ''.join(f'void main_{entry}(nx::CPU& NX_RESTRICT c) {{\n    run_{stage}(c);\n}}\n'
                         for entry, _, stage in stages)
        patched = patch_auxiliary_scene_passes(source)
        for entry, caller, stage in stages:
            body = patched.split(f'main_{entry}(', 1)[1].split('\n}', 1)[0]
            self.assertIn(f'c.x[30] == NXB + 0x{caller}ull && c.x[2] == 0, {stage}', body)
            self.assertLess(body.index('if (auxiliary.skipped()) return;'), body.index(f'run_{stage}(c);'))
        with self.assertRaises(ValueError):
            patch_auxiliary_scene_passes(source.replace('039073C0', '039073C4'))

    def test_depth_trial_wraps_only_the_first_render_list_walk(self):
        source = ('void main_03905108(nx::CPU& NX_RESTRICT c) {\n'
                  '    { uint64_t t = x8; x30 = NXB + 0x3905174ull; nx::call(c, t); }\n'
                  'L_3905174:;\n'
                  '    finish_phase(c);\n}\n')
        patched = patch_depth_traversal(source)
        self.assertIn('c.x[30] == NXB + 0x386d430ull && c.x[2] == 0 && x8 == NXB + 0x3af64d0ull', patched)
        self.assertIn('producer_only_requested()', patched)
        self.assertIn('frame_window().contains(source)', patched)
        self.assertLess(patched.index('guest_depth_traversal'), patched.index('nx::call(c, t);'))
        self.assertIn('        });\n    }\nL_3905174:;\n    finish_phase(c);', patched)
        with self.assertRaises(ValueError):
            patch_depth_traversal(source.replace('nx::call(c, t);', 'other_call(c);'))


class HandleFreeProofTest(unittest.TestCase):
    def test_rejects_an_issued_or_consumed_handle(self):
        source = ('native-exclusive command state 0 0 0 0\n'
                  'native-exclusive command state 60 0 0 0\n'
                  'native-exclusive handle-free state 0 1 0\n'
                  'native-exclusive handle-free state 60 100 0\n')
        checked = verify_launch_isolation(source, 60, [], require_no_handles=True)
        self.assertEqual(checked['retired_recording_ends'], 100)
        with self.assertRaises(ValueError):
            verify_launch_isolation(source.replace('state 60 0 0 0', 'state 60 1 0 0'), 60, [],
                                    require_no_handles=True)
        with self.assertRaises(ValueError):
            verify_launch_isolation(source + 'native-exclusive unexpected handle argument call 1 at 100\n',
                                    60, [], require_no_handles=True)

    def test_payload_free_audit_requires_samples_and_rejects_recording(self):
        source = ('native-exclusive command state 0 0 0 0\n'
                  'native-exclusive handle-free state 0 1 0\n')
        stats = [(0, 10, 0, 0, 1, 0, 0)]
        accounting = 'native-exclusive accounting state 0 0\n'
        checked = verify_launch_isolation(source + accounting, 0, stats, require_account_only=True)
        self.assertEqual(checked['legacy_record_entries'], 0)
        for sample in ('', accounting.replace('0 0', '0 1')):
            with self.assertRaises(ValueError):
                verify_launch_isolation(source + sample, 0, stats, require_account_only=True)


class AccountingRouteTest(unittest.TestCase):
    def test_routes_only_the_registered_payload_handler(self):
        source = ('NX_HLE("nvnCommandBufferDrawElements", DrawElements);\n'
                  'NX_HLE("nvnCommandBufferReportCounter", ReportCounter);\n')
        patched = route(source, 'DrawElements', 'account_command')
        self.assertIn('account_only() ? account_command : DrawElements', patched)
        self.assertIn('NX_HLE("nvnCommandBufferReportCounter", ReportCounter);', patched)
        with self.assertRaises(ValueError):
            route(source, 'DrawArrays', 'account_command')


class TerrainStagingOverlayTest(unittest.TestCase):
    def test_retires_only_after_the_placement_is_captured(self):
        source = ('void main_0146AB80(nx::CPU& NX_RESTRICT c) {\n'
                  '    reserve_node();\n'
                  '    native_capture::live::enqueue(x24,x8,x12,x9,x1,nx::ld<uint64_t>(x29-8));\n'
                  '    prepare_guest_draw();\n'
                  'L_146B05C:;\n'
                  '    return;\n}\n')
        patched = patch_terrain_enqueue(source)
        self.assertLess(patched.index('reserve_node'), patched.index('live::enqueue'))
        self.assertIn('retire_staging && !(x3 & 1)', patched)
        self.assertLess(patched.index('0xffffu'), patched.index('goto L_146B05C'))
        self.assertLess(patched.index('goto L_146B05C'), patched.index('prepare_guest_draw'))
        with self.assertRaises(ValueError):
            patch_terrain_enqueue(source.replace('L_146B05C', 'L_146B060'))
