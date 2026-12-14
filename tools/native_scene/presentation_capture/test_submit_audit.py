import unittest

from tools.native_scene.presentation_capture.submit_audit import read_submit_audit


class SubmitAuditTests(unittest.TestCase):
    def test_retains_each_submit_and_source_readiness(self):
        first = 'native scene submit audit 1379 0 6 10 4 1 2 0 3 0 0 0 0'
        second = 'native scene submit audit 1379 1 2 11 8 0 1 1 0 0 0 0 0'
        rows = read_submit_audit(['boot log', first, second])
        self.assertEqual(len(rows), 2)
        self.assertEqual((rows[0]['scene_ready'], rows[0]['dispatches'], rows[0]['copy_to_cpu']), (0, 1, 0))
        self.assertEqual((rows[1]['scene_ready'], rows[1]['draws'], rows[1]['counter_type0']), (1, 8, 1))

    def test_malformed_audit_rows_fail_closed(self):
        with self.assertRaises(ValueError):
            read_submit_audit(['native scene submit audit 1379 0'])


if __name__ == '__main__':
    unittest.main()
