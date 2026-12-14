import unittest

if __package__:
    from .report import summarize
else:
    from report import summarize


def row(kind, ns, caller="-+0", a=0, b=0, c=0, d=0, e=0, f=0, *, frame=1380):
    return f"native-feedback {kind} {frame} {ns} {caller} {a:x} {b:x} {c:x} {d:x} {e:x} {f:x}\n"


class FeedbackReport(unittest.TestCase):
    def test_observed_counter_reads_match_exact_address_and_value(self):
        result = summarize([
            row("counter_write", 10, a=0x100, b=0x700, c=16, d=1, e=101, f=0x700),
            row("counter_write", 12, a=0x110, b=0x710, c=0, d=2, e=201, f=0x700),
            row("counter_read", 14, "main+37b99c8", a=0x110, b=201),
            row("counter_read", 15, "main+389c664", a=0x110, b=202),
            row("counter_read", 16, "main+37b99ac", a=0x110, b=101),
            row("pool_map", 17, a=0x110),
            row("fence", 18),
        ])
        self.assertEqual(result["counter_writes_by_type"], {"0": 1, "16": 1})
        self.assertEqual(result["counter_reads_by_caller"]["main+37b99c8"],
                         {"matched": 1, "unmatched": 0, "ambiguous": 0})
        self.assertEqual(result["counter_reads_by_caller"]["main+389c664"]["unmatched"], 1)
        self.assertEqual(result["counter_reads_by_caller"]["main+37b99ac"]["unmatched"], 1)
        self.assertEqual(result["matched_counter_pool_generations"], {"700": 1})
        self.assertEqual(result["matched_counter_edges"], [
            dict(reader="main+37b99c8", counter_type=0, pool_generation="700", frames_later=0, reads=1),
        ])
        self.assertEqual(result["unmatched_counter_reads_by_frame"], {1380: 2})
        self.assertEqual(result["intent_calls"]["pool_map"], 1)
        self.assertEqual(result["intent_calls"]["fence"], 1)

    def test_compute_retirements_and_pixel_handoffs_are_distinct(self):
        result = summarize([
            row("texture_copy_queued", 10, a=0x200, b=16),
            row("compute_writeback", 11, a=0x300, b=80, c=7, d=16),
            row("whole_writeback", 12, a=0x200, b=16),
            row("whole_writeback", 12, a=0x400, b=16),
            row("jpeg_handoff", 13, a=0x200, b=16, e=1),
            row("album_texture", 14, a=0x500, c=0x990),
            row("album_cpu_pixels", 15, a=0x600),
        ])
        self.assertEqual(result["compute_writeback"], {"ranges": 1, "bytes_changed": 7, "bytes_copied": 16})
        self.assertEqual(result["pixel_feedback"]["texture_copy_retired"], 1)
        self.assertEqual(result["pixel_feedback"]["jpeg_handoffs_matching_retired_texture_copy"], 1)
        self.assertEqual(result["pixel_feedback"]["album_texture"], 1)
        self.assertEqual(result["pixel_feedback"]["album_cpu_pixels"], 1)
        self.assertEqual(result["whole_writebacks_without_matched_texture_copy"], 1)

    def test_equal_timestamp_values_are_ambiguous(self):
        result = summarize([
            row("counter_write", 10, a=0x100, c=16, e=101),
            row("counter_write", 12, a=0x100, c=0, e=101),
            row("counter_read", 13, "main+389c664", a=0x100, b=101),
        ])
        self.assertEqual(result["counter_reads_by_caller"]["main+389c664"]["ambiguous"], 1)

    def test_counter_origin_comes_from_the_completed_report(self):
        result = summarize([
            row("counter_record", 10, "main+3a03ecc", a=0x700, b=0, frame=1378),
            row("counter_record", 12, "main+37b8f64", a=0x700, b=0, frame=1379),
            row("counter_write", 14, "main+3a03ecc", a=0x100, b=0x700, c=0, d=7, e=101, f=0x700,
                frame=1379),
            row("counter_origin", 15, "main+3a03ecc", a=0x100, b=0x700, c=0, d=1378, e=101, f=0x500,
                frame=1379),
            row("counter_read", 18, "main+389c664", a=0x100, b=101),
        ])
        self.assertEqual(result["matched_counter_origins"], [
            dict(reader="main+389c664", origin="main+3a03ecc", counter_type=0,
                 recorded_to_written_frames=1, written_to_read_frames=1, reads=1)
        ])

    def test_compute_provenance_joins_exact_slot_and_handles_merged_ranges(self):
        result = summarize([
            row('compute_target', 10, a=0x100, b=16, d=0xA, e=1, f=3),
            row('compute_target', 11, a=0x110, b=16, d=0xB, e=2, f=3),
            row('compute_target', 12, a=0x100, b=32, d=0xD, e=3, f=7),
            row('compute_writeback', 13, a=0x100, b=32, c=7, d=16, e=3),
            row('compute_writeback', 14, a=0x118, b=8, c=2, d=4, e=7),
            row('compute_writeback', 15, a=0x110, b=16, c=8, d=12, e=11),
        ])
        self.assertEqual(result['compute_provenance'], [
            dict(writers=[], ranges=1, bytes_changed=8),
            dict(writers=['000000000000000a:1', '000000000000000b:2'], ranges=1, bytes_changed=7),
            dict(writers=['000000000000000d:3'], ranges=1, bytes_changed=2),
        ])

    def test_compute_inputs_match_real_images_and_report_separate_storage_aliases(self):
        result = summarize([
            row('render_target', 10, a=0x10, b=0x100, c=0x7e, d=1, e=1280 << 32 | 720),
            row('render_target', 11, a=0x20, b=0x200, c=0x61, d=0, e=1280 << 32 | 720),
            row('texture_storage', 13, a=0x20, b=0x200, c=0x5000, d=0x1000, e=0x90),
            row('texture_storage', 14, a=0x30, b=0x300, c=0x5100, d=0x100, e=0x90),
            row('compute_sample', 15, a=0xA, b=3, c=0x99, d=0x100, e=0x7e, f=1),
            row('compute_sample', 16, a=0xA, b=4, c=0x30, d=0x300, e=0x61, f=0),
            row('compute_sample_missing', 17, a=0xB, b=3, c=0x49, f=1),
        ])
        self.assertEqual(result['compute_sample_missing'], 1)
        samples = result['compute_sample_aliases']
        self.assertEqual(samples[0]['attached_images'], ['100'])
        self.assertEqual(samples[0]['overlapping_storage_images'], [])
        self.assertEqual(samples[1]['attached_images'], [])
        self.assertEqual(samples[1]['overlapping_storage_images'], ['200'])

    def test_graphics_reads_join_an_earlier_attachment_and_current_destination(self):
        result = summarize([
            row('render_target', 10, a=0x10, b=0x100, c=97, e=1280 << 32 | 720, f=1 << 32),
            row('render_target', 11, a=0x10, b=0x100, c=97, e=1280 << 32 | 720, f=2 << 32),
            row('render_target', 12, a=0x20, b=0x200, c=44, e=1280 << 32 | 720),
            row('graphics_read', 13, a=0xAB, b=2 << 32 | 3, c=0x100, d=0x200,
                e=1 << 32 | 1, f=1),
            row('render_target', 14, a=0x20, b=0x300, c=44, e=1280 << 32 | 720),
            row('graphics_read', 15, a=0xAB, b=2 << 32 | 3, c=0x100, d=0x300,
                e=1 << 32 | 1, f=1),
        ])
        edges = result['graphics_reads']
        self.assertEqual([edge['destination_image'] for edge in edges], ['200', '300'])
        self.assertEqual(edges[0]['source_image'], '100')
        self.assertEqual([view['level'] for view in edges[0]['source_attachments']], [1])
        self.assertEqual(edges[0]['stage'], 'fragment')
        self.assertEqual(edges[0]['binding'], 3)


if __name__ == "__main__":
    unittest.main()
