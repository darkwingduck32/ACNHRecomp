"""Tests for the narrow native terrain BFRES decoder."""
from array import array
from pathlib import Path
from struct import pack_into, unpack_from
import unittest
from unittest.mock import patch

from tools.native_scene.bfres_geometry import GeometryError, _resource_member, decode_geometry

MODELS = Path(__file__).resolve().parents[2] / "private/game/romfs/Model"


@unittest.skipUnless((MODELS / "FldUnit.Nin_NX_NVN.zs").is_file(), "local ACNH assets absent")
class LocalTerrainGeometry(unittest.TestCase):
    def decode(self, archive, model, shape, mesh=0):
        return decode_geometry(MODELS / f"{archive}.Nin_NX_NVN.zs", "output.bfres", model, shape, mesh)

    def test_ground_half_positions_and_native_index_order(self):
        mesh = self.decode("FldUnit", "Base_0", "Base_0__mGrass")
        self.assertEqual(mesh.material, "mGrass")
        self.assertEqual(len(mesh.positions), 4)
        self.assertEqual(mesh.bounds, ((-5.0, 0.0, -5.0), (5.0, 0.0, 5.0)))
        self.assertEqual(mesh.positions[0], (-5.0, 0.0, 5.0))
        self.assertIsInstance(mesh.indices, array)
        self.assertEqual(mesh.indices.typecode, "I")
        self.assertEqual(mesh.indices.itemsize, 4)
        self.assertEqual(len(mesh.indices), 6)
        self.assertEqual(list(mesh.indices), [0, 1, 2, 1, 3, 2])
        self.assertEqual(mesh.stored_boxes[0].center, (0.0, 0.0, 0.0))
        self.assertEqual(mesh.stored_boxes[0].extent, (5.0, 0.0, 5.0))
        self.assertAlmostEqual(mesh.stored_radius, 50 ** 0.5, places=5)

    def test_real_riverbank_and_cliff_float_positions(self):
        river = self.decode("FldUnitRiver", "River5B_0", "GrassA__mGrass")
        cliff = self.decode("FldUnitCliff", "Cliff5B_0", "CliffC__mCliff")
        self.assertEqual((len(river.positions), len(river.indices), river.material), (14, 45, "mGrass"))
        self.assertEqual((len(cliff.positions), len(cliff.indices), cliff.material), (42, 129, "mCliff"))
        self.assertEqual(river.positions[0], (-3.90625, -0.78125, -5.0))
        for mesh in (river, cliff):
            self.assertTrue(all(index < len(mesh.positions) for index in mesh.indices))

    def test_material_texture_names_and_authored_uv_formats(self):
        fixtures = (
            ('FldUnit', 'Base_0', 'Base_0__mGrass', 'mGrass_Grd', (0.0, 1.0)),
            ('FldUnitCliff', 'Cliff5B_0', 'CliffC__mCliff', 'mCliff_Alb', (19964 / 32767, 0.0)),
            ('HouseWallPA00StandardA', 'HouseWallPA00StandardA', 'Back_low__mWallA',
             'mWallA_Alb', (56444 / 65535, 32020 / 65535)),
            ('FldOutWherearenN00', 'FldOutWherearenN00', 'Beach__mBeach',
             'mSand_Alb', (24 / 127, -1.0)),
        )
        for archive, model, shape, texture, uv in fixtures:
            with self.subTest(archive=archive):
                geometry = decode_geometry(MODELS / f'{archive}.Nin_NX_NVN.zs', 'output.bfres', model, shape,
                                           with_texcoords=True)
                self.assertIn(texture, geometry.texture_names)
                self.assertEqual(len(geometry.texcoords), len(geometry.positions))
                self.assertEqual(geometry.texcoords[0], uv)

    def test_bounds_can_match_different_geometry(self):
        a = self.decode("FldUnitRiver", "River3A_0", "GrassA__mGrass")
        b = self.decode("FldUnitRiver", "River4A_0", "GrassA__mGrass")
        self.assertEqual(a.bounds, b.bounds)
        self.assertNotEqual(a.positions, b.positions)
        self.assertNotEqual(a.indices, b.indices)
        a = self.decode("FldUnitRiver", "River3A_0", "PGrassA__mProcGrass")
        b = self.decode("FldUnitRiver", "River4A_0", "PGrassA__mProcGrass")
        self.assertEqual((a.positions, a.indices), (b.positions, b.indices))

    def test_unsupported_or_invalid_vertex_and_index_data(self):
        source = _resource_member(MODELS / "FldUnit.Nin_NX_NVN.zs", "output.bfres")

        def pointer(offset):
            return unpack_from("<Q", source, offset)[0]

        model = pointer(0x28)
        shape = pointer(model + 40)
        mesh = pointer(shape + 24)
        vertex = pointer(shape + 16)
        gpu = pointer(pointer(0xb0) + 8)
        first_index = gpu + unpack_from("<I", source, mesh + 32)[0]
        position_attr = pointer(vertex + 8)
        with patch("tools.native_scene.bfres_geometry._resource_member", return_value=source[:-1]):
            with self.assertRaisesRegex(GeometryError, "file size"):
                self.decode("FldUnit", "Base_0", "Base_0__mGrass")
        for offset, fmt, value, message in [
            (mesh + 36, "<I", 4, "topology"),
            (first_index, "<H", 37, "index exceeds"),
            (position_attr + 8, ">H", 0xFFFF, "position format"),
            (pointer(vertex + 56), "<I", 1, "Position attribute exceeds"),
        ]:
            with self.subTest(message=message):
                invalid = bytearray(source)
                pack_into(fmt, invalid, offset, value)
                with patch("tools.native_scene.bfres_geometry._resource_member", return_value=invalid):
                    with self.assertRaisesRegex(GeometryError, message):
                        self.decode("FldUnit", "Base_0", "Base_0__mGrass")

    def test_missing_shape_and_mesh_report_distinct_failure(self):
        with self.assertRaisesRegex(GeometryError, "shape"):
            self.decode("FldUnit", "Base_0", "missing")
        with self.assertRaisesRegex(GeometryError, "mesh"):
            self.decode("FldUnit", "Base_0", "Base_0__mGrass", 1)


if __name__ == "__main__":
    unittest.main()
