from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

from . import direct_channel_run
from .direct_channel_overlay import AO_MAP, EXTERNAL_MAP, PRIVATE, build_mapping, check_live_sources, compose_consumer
from .direct_channel_run import viewer_frames
from .wave_ao_overlay import headers, mapping


class DirectChannelOverlayTest(unittest.TestCase):
    def test_missing_guest_forwarder_is_rejected(self):
        with self.assertRaises(ValueError):
            compose_consumer('native_capture::live::enqueue(...)\n')

    def test_viewer_requires_every_source_without_a_validation_error(self):
        log = 'live_frame=1380\nlive_frame=1381\nlive_frame=1382\npresented_frames=3\n'
        self.assertEqual(viewer_frames(log, range(1380, 1383)), [1380, 1381, 1382])
        for invalid in (log.replace('live_frame=1381\n', ''), log + 'SYNC-HAZARD', log.replace('frames=3', 'frames=2')):
            with self.assertRaises(ValueError):
                viewer_frames(invalid, range(1380, 1383))

    def test_runner_selects_the_explicit_grass_edge_profile(self):
        argv = ['direct_channel_run', '--case', 'proof', '--player', 'player.exe',
                '--ao', 'record-fallback', '--wave', 'stock']
        for profile, edge, viewer, assets in (
            ([], False, direct_channel_run.VIEWER, direct_channel_run.CATALOG),
            (['--grass-edge', '--clock', '2026-11-22T17:30:00'], True,
             direct_channel_run.GRASS_EDGE_VIEWER, direct_channel_run.GRASS_EDGE_CATALOG),
        ):
            with self.subTest(edge=edge), patch('sys.argv', argv + profile), patch('builtins.print'), \
                    patch.object(direct_channel_run, 'run', return_value={}) as run:
                direct_channel_run.main()
                args = run.call_args.args[0]
                self.assertEqual((args.grass_edge, args.viewer, args.assets), (edge, viewer, assets))
                self.assertEqual(args.clock.isoformat() if args.clock else None, '2026-11-22T17:30:00' if edge else None)

    def test_grass_catalogs_keep_their_generated_producer_contract(self):
        if not AO_MAP.is_file():
            self.skipTest('Verified private AO overlay is absent')
        ao = mapping(AO_MAP, {})
        for catalog in ('native-island-grass-normal', 'native-island-grass-edge'):
            external = PRIVATE / catalog / 'overlay/mapping.json'
            with self.subTest(catalog=catalog), TemporaryDirectory(dir=PRIVATE) as temporary:
                if not external.is_file():
                    self.skipTest(f'Private {catalog} overlay is absent')
                staged = Path(temporary) / 'overlay'
                original, sources, roles = build_mapping(external, AO_MAP, staged)
                for name in ('code_1220.cpp', 'code_1221.cpp', 'code_1245.cpp', 'nvn_vk.cpp'):
                    self.assertEqual(sources[name], original[name])
                    self.assertEqual(roles[name], 'external')
                for name in ('code_454.cpp', 'nvn_cmd.cpp', 'nvn_draw.cpp', 'nvn_replay.cpp', 'nvn_state.cpp'):
                    self.assertEqual(sources[name], ao[name])
                    self.assertEqual(roles[name], 'ao')
                for name in ('live_capture.h', 'live_channel.h', 'frame_stream.h', 'live_scene_extras.h'):
                    self.assertEqual((staged / name).read_bytes(), (external.parent / name).read_bytes())
                if catalog.endswith('-edge'):
                    self.assertIn('live::look(x0,x1,c.x[30]-NXB)', sources['code_1220.cpp'].read_text())
                    self.assertIn('#define NX_COMPILED_NATIVE_LIVE_GRASS_EDGE', sources['code_1245.cpp'].read_text())

    def test_live_variants_require_matching_contracts(self):
        edge = PRIVATE / 'native-island-grass-edge/overlay/mapping.json'
        if not EXTERNAL_MAP.is_file() or not edge.is_file():
            self.skipTest('Private legacy or grass-edge overlay is absent')
        legacy, typed = mapping(EXTERNAL_MAP, {}), mapping(edge, {})
        original_headers, typed_headers = headers(EXTERNAL_MAP.parent), headers(edge.parent)
        # The newly generated normal publisher uses the typed camera without enabling grass-edge.
        normal = dict(typed)
        normal['code_1245.cpp'] = legacy['code_1245.cpp']
        check_live_sources(normal, typed_headers)
        with self.assertRaisesRegex(ValueError, 'matching look handler'):
            check_live_sources(normal, original_headers)
        for name in ('live_scene_extras.h', 'frame_stream.h'):
            with self.subTest(header=name), self.assertRaisesRegex(ValueError, 'grass-edge publisher'):
                check_live_sources(typed, {key: data for key, data in typed_headers.items() if key != name})
        with TemporaryDirectory(dir=PRIVATE) as temporary:
            name = 'code_1220.cpp'
            source = Path(temporary) / name
            source.write_bytes(typed[name].read_bytes() + b'\n')
            with self.assertRaisesRegex(ValueError, 'Unrecognized verified input'):
                check_live_sources({**typed, name: source}, typed_headers)

    def test_pinned_parents_preserve_live_producers_and_audited_guest_calls(self):
        if not EXTERNAL_MAP.is_file() or not AO_MAP.is_file():
            self.skipTest('Verified private parent overlays are absent')
        with TemporaryDirectory(dir=PRIVATE) as temporary:
            staged = Path(temporary) / 'overlay'
            originals, composed, roles = build_mapping(EXTERNAL_MAP, AO_MAP, staged)
            for name in ('code_1220.cpp', 'code_1221.cpp', 'code_1245.cpp', 'nvn_vk.cpp'):
                self.assertEqual(composed[name], originals[name])
                self.assertEqual(roles[name], 'external')
            self.assertEqual({name for name, role in roles.items() if role == 'rebuild'},
                             {'code_446.cpp', 'code_452.cpp'})
            self.assertEqual(roles['code_468.cpp'], 'ao')
            consumer = composed['code_446.cpp'].read_text(encoding='utf-8')
            self.assertEqual(consumer.count('ao_consumer.record(c, t, x20, x28, pair)'), 1)
            self.assertEqual(consumer.count('native_capture::live::enqueue('), 1)
            self.assertEqual(consumer.count('native_capture::live::accepted('), 1)
            river = composed['code_452.cpp'].read_text(encoding='utf-8')
            self.assertEqual(river.count('native_water_live::observe('), 1)
            self.assertEqual(river.count('native_river_material_note(id,x4);'), 1)
            self.assertEqual(river.count('nx_hook(c, NXB + 0x14b76e8ull)'), 1)
