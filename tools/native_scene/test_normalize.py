"""Check that normalization accepts only matching, upstream scene records."""
from pathlib import Path
from dataclasses import replace
from struct import pack
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

from tools.native_scene.bfres_geometry import Geometry
from tools.native_scene.capture import Capture, Record
from tools.native_scene.normalize import normalize
from tools.native_scene.snapshot import Instance, Mesh, Texture


def record(kind, fields, values=()):
    return Record(kind, 0, 1680, fields, pack('<32f', *values, *([0] * (32 - len(values)))))


VIEW = (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0)
MODEL = (1, 0, 0, 3, 0, 1, 0, 4, 0, 0, 1, 5)
CAPTURE = Capture(1680, (
    record(3, (0,) * 6, VIEW),
    record(4, (0,) * 6, (*VIEW, 0, 0, 0, 1)),
    record(1, (17, 28, 3, 4, 5, 6), MODEL),
    record(2, (17, 28, 0, 0, 0, 0)),
    record(2, (17, 23, 0, 0, 0, 0)),
))
ASSET = dict(archive='Model/Terrain.Nin_NX_NVN.zs', member='output.bfres', model='Base', shape='Ground', mesh=0)
ITEM = dict(enqueue=2, accepted=3, asset=ASSET, color=(0.5, 0.8, 0.1, 1), evidence='verified resource')
MANIFEST = dict(frame=1680, extent=[320, 240], view=0, projection=1, items=[ITEM], omissions=[])


class NormalizeTests(unittest.TestCase):
    @patch('tools.native_scene.normalize.decode_geometry')
    def test_snapshot_uses_captured_transform_and_real_indices(self, decode):
        points = ((0, 0, 0), (1, 0, 0), (0, 0, 1))
        decode.return_value = Geometry(points, (0, 2, 1), 'Grass', ((0, 0, 0), (1, 0, 1)), (), None)
        with tempfile.TemporaryDirectory() as temp:
            scene, report = normalize(CAPTURE, MANIFEST, Path(temp))
        self.assertEqual(scene.instances[0].model, MODEL)
        self.assertEqual(scene.meshes[0].indices, (0, 2, 1))
        self.assertEqual(report['triangles'], 1)
        decode.assert_called_once()

    def test_unrelated_topology_is_rejected_before_decode(self):
        manifest = {**MANIFEST, 'items': [{**ITEM, 'accepted': 4}]}
        with self.assertRaisesRegex(ValueError, 'matching terrain node'):
            normalize(CAPTURE, manifest, Path.cwd())

    @patch('tools.native_scene.normalize.decode_geometry')
    def test_mesh_table_is_stable_while_instance_order_is_preserved(self, decode):
        points = ((0, 0, 0), (1, 0, 0), (0, 0, 1))
        decode.return_value = Geometry(points, (0, 2, 1), 'Grass', ((0, 0, 0), (1, 0, 1)), (), None)
        other = {**ITEM, 'asset': {**ASSET, 'shape': 'A section'}}
        with tempfile.TemporaryDirectory() as temp:
            scene, report = normalize(CAPTURE, {**MANIFEST, 'items': [ITEM, other]}, Path(temp))
            reversed_scene, _ = normalize(CAPTURE, {**MANIFEST, 'items': [other, ITEM]}, Path(temp))
        self.assertEqual([mesh['shape'] for mesh in report['meshes']], ['A section', 'Ground'])
        self.assertEqual([instance.mesh for instance in scene.instances], [1, 0])
        self.assertEqual([instance.mesh for instance in reversed_scene.instances], [0, 1])

    @patch('tools.native_scene.normalize.decode_geometry')
    def test_shared_assets_allow_frames_from_different_visible_subsets(self, decode):
        points = ((0, 0, 0), (1, 0, 0), (0, 0, 1))
        decode.return_value = Geometry(points, (0, 2, 1), 'Grass', ((0, 0, 0), (1, 0, 1)), (), None)
        other_asset = {**ASSET, 'shape': 'Far bank'}
        second_manifest = {**MANIFEST, 'items': [{**ITEM, 'asset': other_asset}]}
        with tempfile.TemporaryDirectory() as temp:
            first, report = normalize(CAPTURE, MANIFEST, Path(temp), shared_assets=(other_asset,))
            second, _ = normalize(CAPTURE, second_manifest, Path(temp), shared_assets=(ASSET,))
        self.assertEqual(first.meshes, second.meshes)
        self.assertEqual([mesh['instances'] for mesh in report['meshes']], [0, 1])
        self.assertEqual(first.instances[0].mesh, 1)
        self.assertEqual(second.instances[0].mesh, 0)

    @patch('tools.native_scene.normalize.decode_geometry')
    def test_drum_payload_comes_from_the_selected_camera_frame(self, decode):
        points = ((0, 0, 0), (1, 0, 0), (0, 0, 1))
        decode.return_value = Geometry(points, (0, 2, 1), 'Grass', ((0, 0, 0), (1, 0, 1)), (), None)
        typed = record(50, (0,) * 6, (1, 2, 3, 4, 1, -5, 1, 9167.32421875))
        view = replace(CAPTURE.rows[0], fields=(0, 0, 0x7A8830, 0, 0, 0))
        capture = Capture(1680, (view, *CAPTURE.rows[1:], typed))
        with tempfile.TemporaryDirectory() as temp:
            scene, report = normalize(capture, {**MANIFEST, 'drum': 5}, Path(temp))
        self.assertEqual(scene.drum.wave, (1, 2, 3, 4))
        self.assertEqual(scene.drum.drum, (1, -5, 1, 9167.32421875))
        self.assertEqual(report['drum']['row'], 5)
        with self.assertRaisesRegex(ValueError, 'bent outdoor view'):
            normalize(Capture(1680, (*CAPTURE.rows, typed)), {**MANIFEST, 'drum': 5}, Path.cwd())

    @patch('tools.native_scene.normalize.load_tree_trunks')
    @patch('tools.native_scene.normalize.decode_geometry')
    def test_tree_mesh_slots_follow_terrain_and_count_each_instance(self, decode, trunks):
        points = ((0, 0, 0), (1, 0, 0), (0, 0, 1))
        indices = (0, 2, 1)
        decode.return_value = Geometry(points, indices, 'Grass', ((0, 0, 0), (1, 0, 1)), (), None)
        tree = Instance(0, (1, 1, 1, 1), MODEL)
        cells = ((1, 2), (4, 5))
        trunks.return_value = ([Mesh(points, indices)], [tree, tree], {'cells': list(cells)})
        scene, report = normalize(CAPTURE, MANIFEST, Path.cwd(), tree_cells=cells)
        trunks.assert_called_once_with(CAPTURE, Path.cwd().resolve(), cells=cells)
        self.assertEqual([instance.mesh for instance in scene.instances], [0, 1, 1])
        self.assertEqual((report['triangles'], report['trees']['cells']), (3, list(cells)))

    @patch('tools.native_scene.normalize.load_canopy_preview')
    @patch('tools.native_scene.normalize.load_tree_trunks')
    @patch('tools.native_scene.normalize.decode_geometry')
    def test_canopy_reuses_the_selected_mature_oak_pose(self, decode, trunks, canopy):
        points = ((0, 0, 0), (1, 0, 0), (0, 0, 1))
        indices, uv = (0, 2, 1), ((0, 0), (1, 0), (0, 1))
        decode.return_value = Geometry(points, indices, 'Grass', ((0, 0, 0), (1, 0, 1)), (), None)
        tree = Instance(0, (.5, .25, .125, 1), MODEL)
        trunks.return_value = ([Mesh(points, indices)], [tree], {'sections': [{'model': 'PltTreeOak4'}]})
        canopy.return_value = ([Mesh(points, indices, uv, 0, .5)], [Texture(1, 1, bytes(4))],
                              {'sections': [{'triangles': 1}]})
        scene, report = normalize(CAPTURE, MANIFEST, Path.cwd(), tree_cells=((1, 2),),
                                  albedo_untiler=Path('tiling_test'), tree_canopy_archive=Path('oak.zs'))
        self.assertEqual(scene.instances[-1], Instance(2, (1, 1, 1, 1), MODEL))
        self.assertEqual((scene.meshes[-1].texture, scene.meshes[-1].alpha_cutoff), (0, .5))
        self.assertEqual((report['triangles'], report['trees']['canopy']['instances']), (3, 1))

    @patch('tools.native_scene.normalize.select_equipment')
    @patch('tools.native_scene.normalize.load_player_bottoms')
    @patch('tools.native_scene.normalize.load_player_tops')
    @patch('tools.native_scene.normalize.load_player_cap')
    @patch('tools.native_scene.normalize.load_player_body')
    @patch('tools.native_scene.normalize.decode_geometry')
    def test_player_parts_get_independent_mesh_and_texture_slots(self, decode, body, cap, tops, bottoms, equipment):
        points = ((0, 0, 0), (1, 0, 0), (0, 0, 1))
        indices, uv = (0, 2, 1), ((0, 0), (1, 0), (0, 1))
        decode.return_value = Geometry(points, indices, 'Grass', ((0, 0, 0), (1, 0, 1)), (), None)
        mesh = Mesh(points, indices, uv, 0)
        texture = Texture(1, 1, bytes(4))
        instance = Instance(0, (1, 1, 1, 1), MODEL)
        body.return_value = (mesh, instance, [texture], {'material': 'mSkin'})
        cap.return_value = (mesh, instance, texture, {'material': 'mCap'})
        tops.return_value = (replace(mesh, alpha_cutoff=.5), instance, texture, {'material': 'mTops'})
        equipment.return_value = ()
        options = dict(albedo_untiler=Path('tiler'), include_player=True)
        scene, report = normalize(CAPTURE, MANIFEST, Path.cwd(), **options)
        self.assertEqual([part['material'] for part in report['player']['sections']], ['mSkin', 'mCap', 'mTops'])
        self.assertEqual([item.mesh for item in scene.instances], [0, 1, 2, 3])
        self.assertEqual([item.texture for item in scene.meshes], [None, 0, 1, 2])
        self.assertEqual((scene.meshes[-1].alpha_cutoff, report['triangles']), (.5, 4))
        bottoms.assert_not_called()
        equipment.return_value = (SimpleNamespace(kind='bottoms'),)
        bottoms.return_value = (replace(mesh, alpha_cutoff=.5), instance, texture, {'material': 'mBottoms'})
        scene, report = normalize(CAPTURE, MANIFEST, Path.cwd(), **options)
        self.assertEqual(report['player']['sections'][-1]['material'], 'mBottoms')
        self.assertEqual((scene.instances[-1].mesh, scene.meshes[-1].texture, report['triangles']), (4, 3, 5))


if __name__ == '__main__':
    unittest.main()
