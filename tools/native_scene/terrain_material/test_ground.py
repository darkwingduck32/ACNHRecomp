import unittest
from dataclasses import replace
from hashlib import sha256
from struct import pack_into

from tools.native_scene.bfres_geometry import _Bfres, _resource_member, decode_geometry
from tools.native_scene.reference_capture.live_assets import catalog_snapshot, resident_sections, terrain_catalog
from tools.native_scene.snapshot import Mesh, Scene, Texture
import tools.native_scene.terrain_material as terrain_material
from tools.native_scene.terrain_material import ground
from tools.native_scene.terrain_material.grass_edge import _edge_fields


def rgba(width, height, pixels):
    return Texture(width, height, bytes(channel for pixel in pixels for channel in pixel))


class GroundLookupTests(unittest.TestCase):
    def test_albedo_filter_decodes_srgb_before_filtering(self):
        lut = rgba(2, 1, ((0, 0, 0, 255), (255, 255, 255, 255)))
        self.assertEqual(ground.sample(lut, (0.5, 0.5), repeat=False, srgb=True), (0.5, 0.5, 0.5, 1.0))
        self.assertEqual(ground.sample(lut, (1.0, -2.0), repeat=False, srgb=True), (1.0, 1.0, 1.0, 1.0))

    def test_mix_uses_red_and_alpha_at_different_coordinates(self):
        mix = rgba(2, 1, ((128, 251, 74, 0), (0, 47, 158, 255)))
        lut = rgba(2, 2, ((0, 0, 0, 255), (255, 255, 255, 255),
                          (0, 0, 255, 255), (255, 0, 255, 255)))
        color = ground.base_lookup(lut, mix, (0.75, 0.5), (1.25, -0.5), 0.75)
        self.assertAlmostEqual(color[0], 2 * 128 / 255 - 0.5)
        self.assertEqual(color[1:], (0.0, 1.0))
        self.assertEqual(ground.base_lookup(lut, mix, (1.25, -0.5), (0.75, 0.5), 0.75), (0.0, 0.0, 1.0))
        with self.assertRaises(ValueError):
            ground.base_lookup(lut, mix, (0.25, 0.5), (0.75, 0.5), float('nan'))

    def test_maya_transform_places_the_second_lookup_at_measured_phase(self):
        transform = ground.material_srt_rows((0, 0.2, 0.2, 0, 0, 0))
        projection = ((0.05, 0, 0, 0.5), (0, 0, 0.05, 0.5))
        self.assertAlmostEqual(ground.projected_uv((10, 300, -10), projection, transform)[1], 0.8)
        self.assertAlmostEqual(ground.projected_uv((10, -10, 10), projection, transform)[1], 1.0)
        with self.assertRaisesRegex(ValueError, 'Maya'):
            ground.material_srt_rows((1, 0.2, 0.2, 0, 0, 0))


_ROMFS = ground.PRIVATE / 'game/romfs'
_UNTILER = ground.PRIVATE / 'acnh/build/tiling_test.exe'


@unittest.skipUnless((_ROMFS / 'Model/FldUnit.Nin_NX_NVN.zs').is_file() and _UNTILER.is_file(),
                     'local ACNH assets or untiler absent')
class LocalGroundEvidenceTests(unittest.TestCase):
    def test_edge_rejects_a_changed_authored_normal(self):
        archive = _ROMFS / 'Model/FldUnit.Nin_NX_NVN.zs'
        asset = _Bfres(bytearray(_resource_member(archive, 'output.bfres')))
        model = asset.model(ground.MODEL)
        shape = asset.named_record(asset.u64(model + 40), asset.u16(model + 106), 96, b'FSHP', ground.SHAPE)
        vertex = asset.u64(shape + 16)
        table = asset.u64(vertex + 8)
        normal, = (entry for entry in range(table, table + 16 * asset.data[vertex + 76], 16)
                   if asset.name(asset.u64(entry)) == '_n0')
        index_region, _ = asset.gpu_sections()
        start = index_region[0] + asset.u32(vertex + 72)
        size_table = asset.u64(vertex + 48)
        for stream in range(asset.u16(normal + 14)):
            start = ((start + 7) & ~7) + asset.u32(size_table + 16 * stream)
        first_normal = ((start + 7) & ~7) + asset.u16(normal + 12)
        pack_into('<I', asset.data, first_normal, 511)
        with self.assertRaisesRegex(ValueError, 'vertex basis'):
            _edge_fields(asset)

    def test_certified_grass_uses_common_atlases_on_exact_resident_shapes(self):
        catalog = terrain_catalog(_ROMFS)
        scene = catalog_snapshot(catalog)
        result = terrain_material.add_certified_grass_assets(scene, _ROMFS, _UNTILER, catalog)
        expected = {('FldUnit', 'Base_0', 'Base_0__mGrass')}
        expected.update(('FldUnitCliff', model, shape) for model in ('Cliff3B_0', 'Cliff5B_0', 'Cliff7A_0')
                        for shape in ('GrassB__mGrass', 'GrassT__mGrass'))
        expected.update(('FldUnitRiver', model, 'GrassA__mGrass')
                        for model in ('River2A_0', 'River4A_0', 'River4B_0', 'River5B_0'))
        selected = []
        actual = set()
        for index, section in enumerate(resident_sections(catalog)):
            mesh = result.meshes[index]
            if mesh.grass is None:
                self.assertIs(mesh, scene.meshes[index])
            else:
                selected.append(index)
                actual.add((section.archive, section.model, section.shape))
                self.assertEqual((mesh.grass.mix, mesh.grass.gradient), (0, 1))
        self.assertEqual(actual, expected)
        self.assertEqual([sha256(texture.rgba).hexdigest() for texture in result.textures], [
            'cc2081f4254d0ce93649bd786632a9ca2fe89da2a36ec791b2ebbb44b9023b97',
            '82ffa40e5fdefb068a7441271900d52801101c04b3a6fced4a999facaf41f82d',
        ])
        self.assertEqual(terrain_material.add_certified_grass_assets(result, _ROMFS, _UNTILER, catalog), result)
        meshes = list(scene.meshes)
        meshes[selected[-1]] = Mesh(((0, 0, 0), (1, 0, 0), (0, 1, 0)), (0, 1, 2))
        with self.assertRaisesRegex(ValueError, 'differs from the authored'):
            terrain_material.add_certified_grass_assets(replace(scene, meshes=meshes), _ROMFS, _UNTILER, catalog)

    def test_authored_material_maps_and_november_calendar(self):
        textures, evidence = ground.load_ground(_ROMFS / 'Model/FldUnit.Nin_NX_NVN.zs', _UNTILER)
        self.assertEqual(evidence['aliases']['_ex0'], '_s0')
        self.assertEqual(evidence['sampler_states']['_s0']['wrap'], ('repeat', 'repeat', 'clamp'))
        self.assertEqual(evidence['sampler_states']['_grd0']['wrap'], ('clamp', 'clamp', 'clamp'))
        self.assertEqual(evidence['sampler_states']['_grd0']['filter_flags'], 0x6A)
        self.assertEqual((textures[ground.GRADATION].width, textures[ground.GRADATION].height), (64, 96))
        self.assertEqual((textures[ground.MIX].width, textures[ground.MIX].height), (256, 256))
        self.assertEqual(textures[ground.GRADATION].rgba[:4], bytes((175, 187, 196, 255)))
        self.assertEqual(textures[ground.MIX].rgba[:4], bytes((166, 212, 208, 0)))
        report = ground.november_calendar(_ROMFS / 'Bcsv/SeasonCalendar.bcsv')
        self.assertEqual([(row['day'], row['north_season'], row['south_season']) for row in report],
                         [(15, 2, 0), (24, 2, 0)])

    def test_grass_assets_preserve_other_meshes_and_reuse_typed_textures(self):
        geometry = decode_geometry(_ROMFS / 'Model/FldUnit.Nin_NX_NVN.zs', 'output.bfres', ground.MODEL, ground.SHAPE)
        base = Mesh(geometry.positions, geometry.indices)
        other = Mesh(((0, 0, 0), (1, 0, 0), (0, 1, 0)), (0, 1, 2))
        original = Scene(1, 1, (0,) * 16, (base, other), (), (rgba(1, 1, ((0, 0, 0, 255),)),))
        result = terrain_material.add_grass_assets(original, _ROMFS, _UNTILER, 0)
        self.assertEqual((result.meshes[0].grass.mix, result.meshes[0].grass.gradient), (1, 2))
        self.assertEqual((result.textures[1].srgb, result.textures[1].clamp), (False, False))
        self.assertEqual((result.textures[2].srgb, result.textures[2].clamp), (True, True))
        self.assertEqual(result.textures[1].rgba[:4], bytes((166, 212, 208, 0)))
        self.assertEqual(result.textures[2].rgba[:4], bytes((175, 187, 196, 255)))
        self.assertIs(result.meshes[1], other)
        self.assertEqual(len(original.textures), 1)
        self.assertEqual(terrain_material.add_grass_assets(result, _ROMFS, _UNTILER, 0), result)
        with self.assertRaisesRegex(ValueError, 'Base_0'):
            terrain_material.add_grass_assets(original, _ROMFS, _UNTILER, 1)
