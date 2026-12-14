from struct import pack_into
from types import SimpleNamespace
import unittest

from tools.native_scene.bfres_geometry import GeometryError, _Bfres
from tools.native_scene.model_capture.room_assets import cpp_catalog
from tools.native_scene.model_capture.skin import IDENTITY, matrix_bindings, vertex_influences
from tools.native_scene.snapshot import SkinInfluence


class RoomSkinTests(unittest.TestCase):
    def test_public_interiors_can_bind_the_same_model_to_different_meshes(self):
        def facility(shell, mesh):
            return dict(shell=shell, entries={'SharedCounter': dict(
                first_mesh=mesh, mesh_count=1, bones=1, wall=False,
                skin_meshes=(1,), bindings=((0, IDENTITY),))})

        header = cpp_catalog(facilities=(facility('IdrMarket01', 21), facility('IdrOffice01', 34)))
        self.assertIn('{"IdrMarket01", facility_IdrMarket01_models}', header)
        self.assertIn('{"IdrOffice01", facility_IdrOffice01_models}', header)
        self.assertIn('{"SharedCounter", 21, 1, 1, false, UINT32_MAX, facility_IdrMarket01_SharedCounter_bind', header)
        self.assertIn('{"SharedCounter", 34, 1, 1, false, UINT32_MAX, facility_IdrOffice01_SharedCounter_bind', header)

    def test_smooth_and_rigid_bindings_share_the_authored_slot_order(self):
        blob = bytearray(128)
        blob[:4] = b'FSKL'
        pack_into('<QQ', blob, 24, 64, 72)
        pack_into('<3H', blob, 56, 3, 1, 1)
        pack_into('<2H', blob, 64, 2, 1)
        inverse = (1, 0, 0, -3, 0, 1, 0, -2, 0, 0, 1, -1)
        pack_into('<12f', blob, 72, *inverse)
        self.assertEqual(matrix_bindings(_Bfres(blob), 0), ((2, inverse), (1, IDENTITY)))
        pack_into('<H', blob, 64, 3)
        with self.assertRaisesRegex(GeometryError, 'invalid BFRES skin matrix binding'):
            matrix_bindings(_Bfres(blob), 0)

    def test_three_weight_layout_ignores_unused_packed_lane(self):
        columns = {'_i0': bytes((0, 2, 1, 255)), '_w0': bytes((128, 127, 0, 255))}

        def stream(_offset, _gpu, _region, semantic, _label, formats, active):
            encoding = 0x030B if semantic == '_i0' else 0x010B
            return (formats[encoding][0].unpack(columns[semantic])[:active],)

        shape = bytearray(96)
        shape[90:92] = bytes((3, 1))
        asset = SimpleNamespace(data=shape, u64=lambda _: 16, gpu_sections=lambda: ((0, 32), (32, 64)),
                                vertex_stream=stream)
        self.assertEqual(vertex_influences(asset, 0, 3), (SkinInfluence((0, 2, 0, 0), (128, 127, 0, 0)),))
        with self.assertRaisesRegex(GeometryError, 'invalid BFRES vertex skin influences'):
            vertex_influences(asset, 0, 2)
