import io
from pathlib import Path
from struct import pack
from tempfile import TemporaryDirectory
import unittest

import authored_config
import overlay
import present_overlay
from verify_present_depth import prepared_input
from verify_present_trim import measure_live
from tools.native_scene.capture import Capture, Record
from tools.native_scene.reference_capture import overlay as typed_overlay


class OverlayTest(unittest.TestCase):
    def test_rejects_unpinned_build_or_opcode(self):
        def fake_words():
            result = io.BytesIO()
            for offset, word in overlay.WORDS.items():
                result.seek(offset)
                result.write(word.to_bytes(4, "little"))
            return result

        header = bytearray(0x60)
        header[:4] = b"NSO0"
        header[0x40:0x50] = bytes.fromhex(overlay.BUILD_ID)
        overlay.verify(bytes(header), fake_words())
        header[0x40] ^= 1
        with self.assertRaisesRegex(ValueError, "build ID"):
            overlay.verify(bytes(header), fake_words())
        header[0x40] ^= 1
        words = fake_words()
        words.seek(0x146B400)
        words.write(bytes(4))
        with self.assertRaisesRegex(ValueError, "146b400"):
            overlay.verify(bytes(header), words)

    def test_wraps_only_the_pinned_indirect_call(self):
        site = "    { uint64_t t = x8; x30 = NXB + 0x146b404ull; nx::call(c, t); } // blr x8"
        other = site.replace("146b404", "146b328")
        hooked = overlay.wrap_call(site + "\n" + other)
        self.assertEqual(hooked.count("native_bypass::Call scope"), 1)
        self.assertEqual(hooked.count("nx::call(c, t);"), 2)
        self.assertIn(other, hooked)
        with self.assertRaises(ValueError):
            overlay.wrap_call(site + "\n" + site)

    def test_replaces_each_runtime_anchor_once(self):
        files = overlay.sources(overlay.ROOT)
        command = files["nvn_cmd.cpp"]
        replay = files["nvn_replay.cpp"]
        self.assertIn("g_calls += n;", command)
        self.assertEqual(command.count("native_bypass::recorded("), 1)
        self.assertEqual(replay.count("native_bypass::replayed("), 2)
        self.assertEqual(replay.count("native_bypass::replay_state("), 2)

    def test_cut_keeps_pending_bind_and_logical_accounting(self):
        transformed = overlay.sources(overlay.ROOT)["nvn_cmd.cpp"]
        self.assertTrue(
            "if (native_bypass::diagnostic_cut(cmd, guest, cb->probe_state)) {\n"
            "        visible_boundary(*cb);\n"
            "        ++cb->recording->compacted_commands;\n"
            "        ++probe_cuts;\n"
            "        return;" in transformed
        )
        self.assertEqual(transformed.count("native_bypass::diagnostic_cut("), 1)
        self.assertIn("g_calls += n;", transformed)

    def test_hybrid_marker_falls_through_to_stock_replay(self):
        files = overlay.sources(overlay.ROOT)
        replay = files["nvn_replay.cpp"]
        self.assertIn('#include "../splice.h"', replay)
        self.assertIn("native_hybrid::try_span(cb, st, list, cmd_index)", replay)
        self.assertIn("replay_list(cb, st, *l, depth + 1);", replay)
        self.assertIn("native_bypass::append_hybrid_instance(cmd, *cb->recording);", files["nvn_cmd.cpp"])
        self.assertIn("code_1220.cpp", files)
        self.assertIn("code_1221.cpp", files)

    def test_compaction_keeps_a_fallback_for_each_original_bind_and_call(self):
        files = overlay.sources(overlay.ROOT)
        command = files["nvn_cmd.cpp"]
        replay = files["nvn_replay.cpp"]
        self.assertIn("native_bypass::compact_member(cmd, *cb->recording", command)
        self.assertIn("native_bypass::compact_uniform(cpu, cmd)", command)
        self.assertIn("native_bypass::compact_entry(c, list, index)", replay)
        self.assertIn("before(uniform, depth);", replay)
        self.assertIn("replay_list(cb, st, *child, depth + 1);", replay)

    def test_selector_two_stock_observation_hooks_only_the_exact_replay_span(self):
        files = overlay.sources(overlay.ROOT)
        replay = files["nvn_replay.cpp"]
        debug = files["nvn_debug.cpp"]
        self.assertEqual(replay.count("depth_observation.begin(cb, st, list, cmd_index)"), 1)
        self.assertEqual(replay.count("depth_observation.end(cb, st, cmd_index)"), 1)
        self.assertIn("replay_list(cb, st, *l, depth + 1);", replay)
        self.assertIn("VK_IMAGE_ASPECT_DEPTH_BIT", debug)
        self.assertIn("g_snaps.push_back(snap);", debug)

    def test_native_depth_mode_has_a_separate_marker_and_depth_writing_pipeline(self):
        runtime = (overlay.HERE / "native_bypass_runtime.h").read_text()
        splice = (overlay.HERE / "splice.h").read_text()
        self.assertIn("kHybridDepth", runtime)
        self.assertIn("depth.depthWriteEnable = key.write_depth;", splice)
        self.assertIn("pass_mark_written(depth_run ? 1u << 8 : 1u);", splice)

    def test_drum_producer_capture_is_separate_from_replay_validation(self):
        files = overlay.sources(overlay.ROOT)
        self.assertIn("native_bypass::observe_drum_mgr(x9, x21, 0x146a728);", files["code_445.cpp"])
        self.assertIn("native_bypass::observe_vertex_bank(cpu, cmd);", files["nvn_cmd.cpp"])
        splice = (overlay.HERE / "splice.h").read_text()
        self.assertIn("reference_world_inputs(parent, sequence);", splice)
        self.assertIn("row.subtype != 0 || row.c != 0x39052e0", splice)
        self.assertIn("drum_run ? 0x7a8830 : 0x374b944", splice)

    def test_wave_parser_requires_the_authored_float_array(self):
        keys = b"\xc2\2\0\0" + pack("<3I", 16, 25, 34)
        keys += authored_config.SOURCE_GROUP + b"\0" + authored_config.SOURCE_KEY + b"\0\0\0"
        root = b"\xc1\1\0\0\0\0\0\xc1" + pack("<I", 0x40)
        group = b"\xc1\1\0\0\1\0\0\xc0" + pack("<I", 0x4C)
        array = b"\xc0\4\0\0" + b"\xd2" * 4
        payload = pack("<4f", 2, 3, 4, 5)
        data = b"YB\4\0" + pack("<3I", 16, 0, 0x34) + keys + root + group + array + payload
        self.assertEqual(authored_config.wave_payload(data), payload)
        broken = bytearray(data)
        broken[0x50] = 0xD1
        with self.assertRaisesRegex(ValueError, "authored terrain wave floats"):
            authored_config.wave_payload(bytes(broken))

    def test_upstream_cut_keeps_the_guest_call_on_guard_failure(self):
        files = overlay.sources(overlay.ROOT)
        guest = files["code_446.cpp"]
        recorder = files["nvn_cmd.cpp"]
        self.assertEqual(guest.count("native_bypass::upstream_pair(c, t, x20, x28, pair)"), 1)
        self.assertIn("goto L_146B17C;\n        }\n        nx::call(c, t);", guest)
        self.assertIn("pending = original;\n        return false;", recorder)
        self.assertIn("native_bypass::observe_upstream_call(cmd);", recorder)

    def test_depth_catalog_preserves_each_marker_mesh_and_stock_call(self):
        files = overlay.sources(overlay.ROOT)
        recorder = files["nvn_cmd.cpp"]
        replay = files["nvn_replay.cpp"]
        runtime = (overlay.HERE / "native_bypass_runtime.h").read_text()
        self.assertIn("mesh_slot = select_depth_mesh(pair, source);", recorder)
        self.assertIn("indices.digest != mesh.index_digest", runtime)
        self.assertIn("previous->mask == mesh_slot", runtime)
        self.assertIn("call.mask = 0;", replay)
        self.assertIn("native_hybrid::snapshot_catalog_fallback(cb, st, c, true)", replay)

    def test_post_material_probe_keeps_both_ring_getters(self):
        guest = overlay.sources(overlay.ROOT)["code_446.cpp"]
        self.assertEqual(guest.count("native_bypass::observe_early_draw(x19,"), 1)
        self.assertIn("x30 = NXB + 0x146b2a4ull;", guest)
        self.assertIn("x30 = NXB + 0x146b2b8ull;", guest)
        self.assertIn("native_bypass::upstream_pair(c, t, x20, x28, pair)", guest)

    def test_present_shape_observation_keeps_non_base_stock(self):
        source = (overlay.HERE / "native_bypass.h").read_text()
        recorder = overlay.sources(overlay.ROOT)["nvn_cmd.cpp"]
        self.assertIn("if (shape_probe || color_shapes) observe_upstream_shape(pair, row.words[0]);", source)
        self.assertIn("const bool direct = (base_0 || catalog || widen) && action", source)
        self.assertIn("Row row{color ? 67u : 62u", recorder)
        self.assertIn("mesh_slot = select_color_shape(pair, source);", recorder)

    def test_live_trim_summary_checks_the_ready_source_and_fallback(self):
        with TemporaryDirectory() as directory:
            case = Path(directory)
            log = case / 'stdout.log'
            log.write_text('native terrain trim live 1381 1381 1380 2 366 366 366 2 0 0 0 0 0 0 0\n',
                           encoding='utf-8')
            report = measure_live(case, 'trim', 1380, 1)
            self.assertEqual(report['scoped_physical_recording_savings'], 730)
            self.assertEqual(report['stock_fallback_leaves'], 0)
            with self.assertRaisesRegex(ValueError, 'Unexpected live trim decisions'):
                measure_live(case, 'forced-stock', 1380, 1)
            log.write_text('native terrain trim live 1381 1381 1379 2 366 366 366 2 0 0 0 0 0 0 0\n',
                           encoding='utf-8')
            with self.assertRaisesRegex(ValueError, 'exact ready source'):
                measure_live(case, 'trim', 1380, 1)

    def test_widened_live_summary_matches_shape_and_actual_fallback_draws(self):
        with TemporaryDirectory() as directory:
            case = Path(directory)
            log = case / 'stdout.log'
            line = 'native terrain trim live 1381 1381 1380 3 416 416 415 2 0 0 0 1 0 0 0 1 366 366 50 49\n'
            log.write_text(line, encoding='utf-8')
            report = measure_live(case, 'trim', 1380, 1, ('Base_0', 'CliffGrass'))
            self.assertEqual(report['actual_stock_fallback_draws'], 1)
            self.assertEqual(report['color_shapes']['CliffGrass'], {'recorded': 50, 'omitted': 49})
            log.write_text(line.replace('0 0 0 1 366', '0 0 0 0 366'), encoding='utf-8')
            with self.assertRaisesRegex(ValueError, 'fallback draw count'):
                measure_live(case, 'trim', 1380, 1, ('Base_0', 'CliffGrass'))

    def test_prepared_depth_input_checks_the_exact_source_and_constants(self):
        source, replay = 1380, 1381
        view = (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0)
        projection = (*view, 0, 0, 0, 1, 0, 100000, 0, 0, 0, 0, 16 / 9)
        camera = (1, 0, 0, 0, -0.0, -1, -0.0, -0.0, 0, 0, .5, .5, 0, 0, 0, 1)
        field = (1, 2, 3, 4, 5, 6, 7, 9167.32421875)
        rows = (Record(3, 0, source, (0, 0, 0x7A8830, 0, 0, 0), pack('<12f', *view)),
                Record(4, 0, source, (0, 0, 0x37E567C, 0, 0, 0), pack('<23f', *projection)),
                Record(50, 0, source, (0,) * 6, pack('<8f', *field)))
        matched = Record(68, 0, replay, (source, 0, 0, 0, 0, 0), pack('<24f', *camera, *field))
        stale = Record(68, 0, replay, (source - 1, 0, 0, 0, 0, 0), matched.words)
        prepared_input(Capture(source, (*rows, matched)))
        with self.assertRaisesRegex(ValueError, 'prepared depth input'):
            prepared_input(Capture(source, (*rows, stale)))

    def test_present_composition_keeps_typed_producer_and_original_fallback(self):
        game = overlay.ROOT / "private/handoff-camera/gen/main"
        runtime = overlay.ROOT / "private/handoff-camera/staged/runtime/src/nvn"
        with TemporaryDirectory() as directory:
            local = Path(directory)
            mapping = {name: local / name for name in ("code_446.cpp", "code_1245.cpp", "nvn_vk.cpp")}
            mapping["code_446.cpp"].write_text("#define NX_COMPILED_NATIVE_PRESENT\n" + typed_overlay.terrain(
                (game / "code_446.cpp").read_text(encoding="utf-8"), live_base_ground=True), encoding="utf-8")
            mapping["code_1245.cpp"].write_text("#define NX_COMPILED_NATIVE_PRESENT\n" + typed_overlay.live_pass(
                (game / "code_1245.cpp").read_text(encoding="utf-8")), encoding="utf-8")
            mapping["nvn_vk.cpp"].write_text("if (native_presentation::prepare_before_replay())\n"
                                           "native_presentation::prepared_source.store(source, std::memory_order_relaxed)\n"
                                           "native_presentation::prepared_frame.store(frame, std::memory_order_release)",
                                           encoding="utf-8")
            composed = present_overlay.composed_sources(mapping, runtime)
        self.assertEqual(composed["code_446.cpp"].count("native_capture::live::enqueue("), 1)
        self.assertIn("native_bypass::Consumer terrain_consumer(c.x[30] - NXB, false);", composed["code_446.cpp"])
        self.assertEqual(composed["code_1245.cpp"].count("FramePublication native_frame"), 1)
        self.assertIn("if (!native_bypass::present_trim_frame(capture_frame) || native_capture::sink().range(capture_frame))",
                      composed["code_1245.cpp"])
        self.assertIn("native_trim::try_span(st, list, c, child_ok)", composed["nvn_replay.cpp"])
        self.assertIn("replay_list(cb, st, *child, depth + 1);", composed["nvn_replay.cpp"])


if __name__ == "__main__":
    unittest.main()
