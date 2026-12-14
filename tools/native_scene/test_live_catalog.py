from dataclasses import replace
from pathlib import Path
from tempfile import TemporaryDirectory
from types import SimpleNamespace
import unittest
from unittest.mock import patch

from tools.native_scene.reference_capture import live_assets, verify_live, verify_producers
from tools.native_scene.snapshot import Mesh, WaterSurface, write_snapshot


class LiveCatalogTests(unittest.TestCase):
    def catalog(self):
        ground = Mesh(((0, 0, 0), (1, 0, 0), (0, 0, 1)), (0, 1, 2))
        wall = Mesh(((0, 0, 0), (0, 1, 0), (0, 0, 1)), (0, 2, 1))
        section = live_assets.TerrainSection
        return (
            section('FldUnitCliff', 'Cliff7A_0', 'Top', 'mGrass', ground),
            section('FldUnitCliff', 'Cliff7A_0', 'Face', 'mCliff', wall),
        )

    def test_asset_validation_checks_mesh_payload_and_slot_order(self):
        catalog = self.catalog()
        with TemporaryDirectory() as directory:
            path = Path(directory) / 'terrain.nxs'
            live_assets.write_catalog_assets(path, catalog)
            expected = live_assets.catalog_fingerprint(catalog)
            self.assertEqual(live_assets.validate_catalog_assets(path, catalog), expected)
            header = live_assets.cpp_catalog(catalog)
            self.assertIn(expected, header)
            self.assertLess(header.index('    {1, {'), header.index('    {0, {'))
            scene = live_assets.catalog_snapshot(catalog)
            write_snapshot(path, replace(scene, meshes=scene.meshes[::-1]))
            with self.assertRaisesRegex(ValueError, 'local opaque terrain catalog'):
                live_assets.validate_catalog_assets(path, catalog)
            live_assets.write_catalog_assets(path, catalog)
            data = bytearray(path.read_bytes())
            data[95] ^= 1
            path.write_bytes(data)
            with self.assertRaisesRegex(ValueError, 'local opaque terrain catalog'):
                live_assets.validate_catalog_assets(path, catalog)

        self.assertEqual([section.shape for section in live_assets.resident_sections(catalog)], ['Face', 'Top'])
        self.assertNotEqual(live_assets.catalog_fingerprint(catalog),
                            live_assets.catalog_fingerprint(catalog[::-1]))

    def test_raw_identity_requires_exact_model_and_archive_paths(self):
        archive = {'base': 'resource', 'offsets': [56, 72, 32]}
        model = {'base': 'model', 'offsets': [8]}
        record = {'candidates': ['Cliff7A_0', 'FldUnitCliff', 'untitled'],
                  'paths': {'Cliff7A_0': model, 'FldUnitCliff': archive,
                            'untitled': {'base': 'resource', 'offsets': [8, 72, 56]}}}
        unsupported = {**record, 'paths': {**record['paths'], 'FldUnitCliff': model}}
        identities = verify_live.proven_terrain_identities({'0x1': record, '0x2': unsupported}, self.catalog())
        self.assertEqual(identities, {'0x1': {'candidates': ['FldUnitCliff', 'Cliff7A_0']}})

    def test_river_bed_is_only_selected_from_the_river_archive_and_preserves_the_color(self):
        calls = {}

        def decode(archive, _, materials):
            calls[archive.name.split('.')[0]] = set(materials)
            return ()

        romfs = Path('romfs')
        with patch.object(live_assets, 'decode_single_mesh_sections', decode):
            live_assets.terrain_catalog(romfs)
            self.assertTrue(all('mRiver' not in value for value in calls.values()))
            live_assets.terrain_catalog(romfs, river_bed=True)
            self.assertEqual([name for name, value in calls.items() if 'mRiver' in value], ['FldUnitRiver'])
        before = self.catalog()
        bed = live_assets.TerrainSection('FldUnitRiver', 'River0A_0', 'RiverAC__mRiver', 'mRiver', before[0].mesh)
        self.assertEqual(bed.color, (0.65, 0.54, 0.33, 1))
        self.assertNotEqual(live_assets.catalog_fingerprint(before), live_assets.catalog_fingerprint((*before, bed)))

    def test_field_grass_uses_its_own_archive_and_slots(self):
        calls = {}

        def decode(archive, _, materials):
            calls[archive.name.split('.')[0]] = set(materials)
            return ()

        with patch.object(live_assets, 'decode_single_mesh_sections', decode):
            live_assets.terrain_catalog(Path('romfs'))
            self.assertNotIn('FldProcGrass', calls)
            live_assets.terrain_catalog(Path('romfs'), field_grass=True)
            self.assertEqual(calls['FldProcGrass'], {'mProcGrass', 'mProcGrassSnow'})
            self.assertNotIn('mProcGrass', calls['FldUnit'])
        ground = self.catalog()
        blades = replace(ground[0], archive='FldProcGrass', model='FldProcGrass_00', material='mProcGrass')
        self.assertEqual(live_assets.field_grass_slots((*ground, blades)), (0,))
        self.assertNotEqual(live_assets.catalog_fingerprint(ground),
                            live_assets.catalog_fingerprint((*ground, blades)))

    def test_waterfall_surface_and_bank_use_distinct_native_materials(self):
        geometry = self.catalog()[0].mesh

        def decode(archive, _, materials):
            if not archive.name.startswith('FldUnitFall.'):
                return ()
            self.assertNotIn('mGrassRiverXlu', materials)
            return tuple(('Fall200_0', SimpleNamespace(name=name, material=name), geometry)
                         for name in ('mRiver2Cliff', 'mWaterfall', 'mGrass'))

        with patch.object(live_assets, 'decode_single_mesh_sections', decode):
            self.assertEqual(live_assets.terrain_catalog(Path('romfs')), ())
            catalog = live_assets.terrain_catalog(Path('romfs'), waterfalls=True)
        bank, surface, _ = catalog
        self.assertEqual(bank.albedo, 'mCliff_Alb')
        self.assertIsNone(bank.mesh.water)
        self.assertEqual(surface.mesh.water, WaterSurface.WATERFALL)
        self.assertEqual(len(live_assets.waterfall_slots(catalog)), 1)
        self.assertEqual(len(live_assets.waterfall_bank_grass_slots(catalog)), 1)

    def test_producer_reports_require_zero_selector_callbacks_and_no_late_rows(self):
        line = ('native scene live producers: frame 1380 enrolled 4399 catalog_nodes 2350 '
                'instances 2656 projection_sources 2 accept_calls 0\n')
        with TemporaryDirectory() as directory:
            path = Path(directory) / 'stdout.log'
            path.write_text(line, encoding='utf-8')
            self.assertEqual(verify_producers.published_reports(path), {1380: (4399, 2350, 2656, 2)})
            path.write_text(line.replace('accept_calls 0', 'accept_calls 1'), encoding='utf-8')
            with self.assertRaisesRegex(ValueError, 'selector callback'):
                verify_producers.published_reports(path)
            path.write_text(line + 'native scene live: producer-only frame 1380 rejected: late producer\n',
                            encoding='utf-8')
            with self.assertRaisesRegex(ValueError, 'late producer'):
                verify_producers.published_reports(path)
