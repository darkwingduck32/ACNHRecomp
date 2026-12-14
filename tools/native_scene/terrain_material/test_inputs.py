import struct
import unittest
from dataclasses import replace
from unittest.mock import patch

from ..camera import OUTDOOR_BENT_VIEW_CALLER, vulkan_view_projection
from ..capture import Capture, Record
from ..snapshot import DrumParameters, Scene, Texture
from .assets import add_captured_grass_edge
from .ground import GRADATION, MIX
from .lookup_vectors import compare_results, make_vectors
from .verify_inputs import KIND, report
import tools.native_scene.terrain_material as terrain_material


def sample(subtype, values, *, frame=1380, fields=(1, 0x39052E0, 0, 0, 0, 0), kind=KIND):
    return Record(kind, subtype, frame, fields, struct.pack('<32f', *(values + [0] * (32 - len(values)))))


class GrassSourceTest(unittest.TestCase):
    def test_captured_edge_requires_the_camera_frames_drum(self):
        view = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0]
        projection = [*view, 0, 0, 0, 1]
        wave, bend = [0, 1, 0, 1], [1, -24, 1, 0]
        rows = (
            sample(0, [0.5]),
            sample(0, [*view, 1, 2, 3], kind=3, fields=(0, 0, OUTDOOR_BENT_VIEW_CALLER, 0, 0, 0)),
            sample(0, [*projection, 0, 100000, 0, 0, 0, 0, 1], kind=4, fields=(0, 0, 0x3883AB0, 0, 0, 0)),
            sample(1, [*wave, *bend], kind=50),
            sample(0, [0.5], kind=111, fields=(1, 0x153E23C, 0, 0, 0, 0)),
            sample(1, [0.5], kind=111, fields=(1, 0x152E9B4, 1, 0x141, 0, 0)),
            sample(2, [0.5], kind=111, fields=(1, 0x39052E0, 0, 0, 0, 0)),
        )
        capture = Capture(1380, rows)
        camera = vulkan_view_projection(rows[1].floats(0, 12), rows[2].floats(0, 16))
        scene = Scene(1, 1, camera, (), (), (Texture(1, 1, bytes(4)),),
                      grass=terrain_material.select_grass_parameters(capture))
        stale = DrumParameters(tuple(wave), (bend[0], bend[1] - 1, *bend[2:]))
        with patch(f'{add_captured_grass_edge.__module__}.add_grass_edge_assets', side_effect=lambda scene, *_: scene):
            for deformation in (None, stale):
                with self.subTest(deformation=deformation), self.assertRaisesRegex(ValueError, 'Drum'):
                    add_captured_grass_edge(replace(scene, drum=deformation), capture, None, None, 0)
            matched = replace(scene, drum=DrumParameters(tuple(wave), tuple(bend)))
            self.assertEqual(add_captured_grass_edge(matched, capture, None, None, 0).grass_edge.ratio, 0.5)

    def test_typed_source_with_independent_stock_comparison(self):
        rows = list(range(12))
        scroll = list(range(12, 18))
        wave = [0.028, 1.1, 0.018, 1.1]
        source = sample(0, [325 / 365] + rows + scroll + wave)
        stock = sample(4, [325 / 365] + rows[4:12] + [0] * 16 + wave, frame=1381)
        result = report(Capture(1380, (source, stock)), require_stock=True)
        self.assertTrue(result['calendar_matches'])
        self.assertTrue(result['field_wave_matches'])
        self.assertEqual(result['stock_projection_scene_row_matches'], [[1], [2]])
        self.assertEqual(result['typed_uv_scroll'], [(12, 13), (14, 15), (16, 17)])

    def test_stock_is_optional_for_typed_observation(self):
        source = sample(0, [0.5])
        capture = Capture(1380, (source,))
        self.assertEqual(report(capture)['typed_calendar_coordinate'], 0.5)
        with self.assertRaisesRegex(ValueError, 'no independent stock'):
            report(capture, require_stock=True)

    def test_missing_center_frame_fails(self):
        with self.assertRaisesRegex(ValueError, 'no typed grass inputs'):
            report(Capture(1380, (sample(0, [0], frame=1379),)))

    def test_lookup_vectors_use_typed_inputs_and_check_gpu_buffer(self):
        scene = sample(0, [0.39, 0.05, 0, 0, 0.5, 0, 0, 0.05, 0.5])
        stock = sample(4, [float('nan')], frame=1381)
        texture = Texture(1, 1, bytes((0, 255, 0, 255)))
        material = {'texture_srt': {'tex_srt0': (0, 1, 1, 0, 0, 0), 'tex_srt1': (0, 0.2, 0.2, 0, 0, 0)}}
        manifest, buffers = make_vectors({MIX: texture, GRADATION: texture}, material, Capture(1380, (scene, stock)))
        self.assertEqual(len(manifest['cases']), 7)
        self.assertEqual(len(buffers['parameters.bin']), 80)
        expected = buffers['expected.bin']
        self.assertEqual(len(expected), 224)
        self.assertEqual(compare_results(expected, expected, uv_limit=0, color_limit=0),
                         {'max_uv_error': 0, 'max_linear_color_error': 0})
        with self.assertRaisesRegex(ValueError, 'diverged'):
            compare_results(expected, bytes(len(expected)), uv_limit=1e-6, color_limit=0.005)

    def test_grass_parameters_use_only_the_outdoor_entry_at_the_requested_frame(self):
        start = [0.25, 0.05, 0, 0, 0.5, 0, 0, 0.05, 0.5]
        source = sample(0, start)
        other_frame = sample(0, [0.75, *start[1:]], frame=1379)
        ignored = sample(4, [0.9], frame=1381)
        result = terrain_material.select_grass_parameters(Capture(1380, (ignored, source, other_frame)))
        self.assertEqual(result.season, 0.25)
        self.assertEqual(result.project_u, source.floats(1, 4))
        self.assertEqual(result.project_v, source.floats(5, 4))
        self.assertEqual(result.uv0, (1, 1, 0, 0))
        self.assertEqual(struct.pack('<4f', *result.uv1), struct.pack('<4f', 0.2, 0.2, 0, 0.8))

    def test_grass_parameters_reject_missing_duplicate_and_non_finite_data(self):
        valid = sample(0, [0.5])
        invalid = sample(0, [0.5, float('nan')])
        for rows in ((), (valid, valid), (invalid,), (sample(0, [-0.2]),),
                     (sample(0, [0.5], fields=(0, 0x39052E0, 0, 0, 0, 0)),)):
            with self.subTest(rows=rows), self.assertRaises(ValueError):
                terrain_material.select_grass_parameters(Capture(1380, rows))

    def test_legacy_grass_and_player_body_share_kind_without_ambiguity(self):
        self.assertEqual(KIND, 82)
        player = sample(0, [0.9], fields=(1, 0x5020A29830, 0, 0, 0, 0), kind=71)
        legacy = sample(0, [0.25], kind=71)
        unpinned_reference = sample(4, [0.9], frame=1381, kind=71)
        capture = Capture(1380, (player, legacy, unpinned_reference))
        self.assertEqual(terrain_material.select_grass_parameters(capture).season, 0.25)
        self.assertEqual(report(capture)['typed_calendar_coordinate'], 0.25)
        with self.assertRaisesRegex(ValueError, 'no independent stock'):
            report(capture, require_stock=True)
        with self.assertRaisesRegex(ValueError, 'expected one typed'):
            terrain_material.select_grass_parameters(Capture(1380, (player,)))


if __name__ == '__main__':
    unittest.main()
