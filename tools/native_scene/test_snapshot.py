"""Contract tests for the CPU-only native scene snapshot writer."""
from dataclasses import replace
from pathlib import Path
from struct import pack
from tempfile import TemporaryDirectory
import unittest

from snapshot import (MAX_SNAPSHOT_TEXTURES, DrumParameters, FoliageTextures, GrassEdgeParameters, GrassParameters,
                      GrassTextures, Instance, Mesh, Scene, SkinInfluence, Sprite, Texture, WaterSurface, write_snapshot)


IDENTITY_4 = (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1)
MODEL = (1, 0, 0, 0.125, 0, 1, 0, 0.25, 0, 0, 1, 0.5)
POSITIONS = ((-0.5, -0.5, 0), (0.5, -0.5, 0), (0, 0.5, 0))
MESH = Mesh(POSITIONS, (0, 1, 2))
INSTANCE = Instance(0, (1, 0, 0, 1), MODEL)
SCENE = Scene(320, 240, IDENTITY_4, (MESH,), (INSTANCE,))


class SnapshotTests(unittest.TestCase):
    def run_write(self, scene):
        with TemporaryDirectory() as directory:
            path = Path(directory) / 'scene.nxs'
            write_snapshot(path, scene)
            return path.read_bytes()

    def test_wire_bytes_use_row_major_transforms(self):
        expected = pack('<4s4I16f', b'NXS1', 320, 240, 1, 1, *IDENTITY_4)
        expected += pack('<2I9f3I', 3, 3, *sum(POSITIONS, ()), 0, 1, 2)
        expected += pack('<I4f12f', 0, 1, 0, 0, 1, *MODEL)
        self.assertEqual(self.run_write(SCENE), expected)

    def test_rejects_out_of_range_mesh(self):
        with self.assertRaisesRegex(ValueError, 'mesh reference'):
            self.run_write(replace(SCENE, instances=(replace(INSTANCE, mesh=1),)))

    def test_water_catalog_records_only_explicit_surface_meshes(self):
        river = replace(MESH, water=WaterSurface.RIVER)
        ocean = replace(MESH, water=WaterSurface.OCEAN)
        wire = self.run_write(replace(SCENE, meshes=(river, MESH, ocean)))
        self.assertEqual(wire[:4], b'NXSA')
        self.assertEqual(wire[-20:], pack('<5I', 2, 0, 1, 2, 2))
        for mesh in (replace(river, alpha_cutoff=.5), replace(ocean, water=3)):
            with self.assertRaisesRegex(ValueError, 'water surface mesh layout'):
                self.run_write(replace(SCENE, meshes=(mesh,)))

    def test_alpha_blended_material_table_extends_the_water_catalog(self):
        glass = replace(MESH, texcoords=((0, 0), (1, 0), (0, 1)), texture=0, alpha_blend=True)
        river = replace(MESH, water=WaterSurface.RIVER)
        scene = replace(SCENE, meshes=(river, glass), textures=(Texture(1, 1, bytes(4)),))
        wire = self.run_write(scene)
        self.assertEqual(wire[:4], b'NXSB')
        self.assertEqual(wire[-20:], pack('<5I', 1, 0, 1, 1, 1))
        self.assertEqual(self.run_write(replace(scene, meshes=(glass,)))[-12:], pack('<3I', 0, 1, 0))
        for mesh in (replace(glass, alpha_cutoff=.5), replace(glass, texture=None)):
            with self.assertRaisesRegex(ValueError, 'alpha-blended mesh layout'):
                self.run_write(replace(scene, meshes=(mesh,)))

    def test_rejects_bad_triangle_index(self):
        with self.assertRaisesRegex(ValueError, 'triangle index'):
            self.run_write(replace(SCENE, meshes=(replace(MESH, indices=(0, 1, 3)),)))

    def test_rejects_nonfinite_camera(self):
        with self.assertRaisesRegex(ValueError, 'view projection'):
            self.run_write(replace(SCENE, view_projection=(float('nan'), *IDENTITY_4[1:])))

    def test_rejects_malformed_mesh_tuple(self):
        with self.assertRaisesRegex(ValueError, 'position'):
            self.run_write(replace(SCENE, meshes=(replace(MESH, positions=((0, 0), *POSITIONS[1:])),)))

    def test_textures_add_versioned_rgba_and_uv_data_without_changing_instance_layout(self):
        rgba = bytes((255, 0, 0, 255, 0, 255, 0, 255))
        textured = replace(MESH, texcoords=((0, 0), (1, 0), (0, 1)), texture=0)
        scene = replace(SCENE, meshes=(textured,), textures=(Texture(2, 1, rgba),))
        expected = pack('<4s4I16f', b'NXS2', 320, 240, 1, 1, *IDENTITY_4)
        expected += pack('<3I', 1, 2, 1) + rgba
        expected += pack('<3I9f3I6f', 3, 3, 1, *sum(POSITIONS, ()), 0, 1, 2, 0, 0, 1, 0, 0, 1)
        expected += pack('<I4f12f', 0, 1, 0, 0, 1, *MODEL)
        self.assertEqual(self.run_write(scene), expected)

    def test_rejects_missing_uvs_or_truncated_texels(self):
        texture = Texture(2, 1, bytes(8))
        scene = replace(SCENE, meshes=(replace(MESH, texture=0),), textures=(texture,))
        with self.assertRaisesRegex(ValueError, 'texture coordinate count'):
            self.run_write(scene)
        with self.assertRaisesRegex(ValueError, 'texture bytes'):
            self.run_write(replace(scene, textures=(replace(texture, rgba=bytes(7)),)))

    def test_combined_catalog_accepts_high_texture_slots_within_limit(self):
        texture = Texture(1, 1, bytes(4))
        textures = (texture,) * MAX_SNAPSHOT_TEXTURES
        mesh = replace(MESH, texcoords=((0, 0), (1, 0), (0, 1)), texture=len(textures) - 1)
        scene = replace(SCENE, meshes=(mesh,), textures=textures)
        self.assertEqual(self.run_write(scene)[84:88], pack('<I', len(textures)))
        with self.assertRaisesRegex(ValueError, 'texture count'):
            self.run_write(replace(scene, textures=(*textures, texture)))

    def test_drum_uses_version_three_and_allows_a_flat_material_table(self):
        warp = DrumParameters((.01, .5, .02, .75), (18, -650, 1, 9167.32421875))
        actual = self.run_write(replace(SCENE, drum=warp))
        expected = pack('<4s4I16f8f', b'NXS3', 320, 240, 1, 1, *IDENTITY_4, *warp.wave, *warp.drum)
        expected += pack('<4I9f3I', 0, 3, 3, 0, *sum(POSITIONS, ()), 0, 1, 2)
        expected += pack('<I4f12f', 0, 1, 0, 0, 1, *MODEL)
        self.assertEqual(actual, expected)
        with self.assertRaisesRegex(ValueError, 'Drum radius or angle'):
            self.run_write(replace(SCENE, drum=replace(warp, drum=(0, -650, 1, 9167))))

    def test_masked_mesh_wire_keeps_alpha_cutoff_and_optional_drum(self):
        rgba = bytes((0, 255, 0, 127, 0, 255, 0, 128))
        masked = replace(MESH, texcoords=((0, 0), (1, 0), (0, 1)), texture=0, alpha_cutoff=.5)
        scene = replace(SCENE, meshes=(masked,), textures=(Texture(2, 1, rgba),))
        expected = pack('<4s4I16f', b'NXS4', 320, 240, 1, 1, *IDENTITY_4)
        expected += pack('<4I', 0, 1, 2, 1) + rgba
        expected += pack('<3If9f3I6f', 3, 3, 1, .5, *sum(POSITIONS, ()), 0, 1, 2, 0, 0, 1, 0, 0, 1)
        expected += pack('<I4f12f', 0, 1, 0, 0, 1, *MODEL)
        self.assertEqual(self.run_write(scene), expected)

        warp = DrumParameters((.01, .5, .02, .75), (18, -650, 1, 9167.32421875))
        self.assertEqual(self.run_write(replace(scene, drum=warp)),
                         expected[:84] + pack('<I8f', 1, *warp.wave, *warp.drum) + expected[88:])

    def test_alpha_cutoff_needs_a_texture_and_finite_unit_value(self):
        with self.assertRaisesRegex(ValueError, 'alpha cutoff'):
            self.run_write(replace(SCENE, meshes=(replace(MESH, alpha_cutoff=.5),)))
        mesh = replace(MESH, texcoords=((0, 0), (1, 0), (0, 1)), texture=0)
        for invalid in (-.01, 1.01, float('nan')):
            with self.subTest(invalid=invalid), self.assertRaisesRegex(ValueError, 'alpha cutoff'):
                self.run_write(replace(SCENE, meshes=(replace(mesh, alpha_cutoff=invalid),),
                                       textures=(Texture(1, 1, bytes(4)),)))

    def test_skinning_wire_keeps_authored_vertices_and_scopes_the_pose_to_the_instance(self):
        influences = (SkinInfluence((0, 1, 255, 255), (128, 127, 0, 0)),) * 3
        mesh = replace(MESH, texcoords=((0, 0), (1, 0), (0, 1)), texture=0, skin=influences, joint_count=2)
        scene = replace(SCENE, meshes=(mesh,), instances=(replace(INSTANCE, palette_offset=0),),
                        textures=(Texture(1, 1, bytes(4)),), bone_palette=(MODEL, MODEL))
        expected = pack('<4s4I16f', b'NXS5', 320, 240, 1, 1, *IDENTITY_4)
        expected += pack('<4I', 0, 1, 1, 1) + bytes(4)
        expected += pack('<I24f', 2, *MODEL, *MODEL)
        expected += pack('<3IfI9f3I6f', 3, 3, 1, -1, 2, *sum(POSITIONS, ()), 0, 1, 2, 0, 0, 1, 0, 0, 1)
        expected += bytes((0, 1, 255, 255, 128, 127, 0, 0)) * 3
        expected += pack('<I4f12fI', 0, 1, 0, 0, 1, *MODEL, 0)
        self.assertEqual(self.run_write(scene), expected)
        with self.assertRaisesRegex(ValueError, 'palette offset'):
            self.run_write(replace(scene, instances=(replace(INSTANCE, palette_offset=1),)))
        bad = replace(influences[0], joints=(0, 2, 255, 255))
        with self.assertRaisesRegex(ValueError, 'joint index'):
            self.run_write(replace(scene, meshes=(replace(mesh, skin=(bad, *influences[1:])),)))

    def test_grass_wire_preserves_texture_roles_and_frame_parameters(self):
        material = replace(MESH, grass=GrassTextures(0, 1))
        grass = GrassParameters((1, 0, 0, .5), (0, 0, 1, .5), (1, 1, 0, 0), (.2, .2, 0, .8), .4)
        mix, gradient = Texture(1, 1, bytes(4)), Texture(1, 1, b'\x10\x20\x30\xff', srgb=True, clamp=True)
        scene = replace(SCENE, meshes=(material,), textures=(mix, gradient), grass=grass)
        expected = pack('<4s4I16fI', b'NXS6', 320, 240, 1, 1, *IDENTITY_4, 2)
        expected += pack('<17fI', *grass.project_u, *grass.project_v, *grass.uv0, *grass.uv1, grass.season, 2)
        expected += pack('<3I', 1, 1, 0) + mix.rgba + pack('<3I', 1, 1, 3) + gradient.rgba
        expected += pack('<4If3I9f3I', 0, 3, 3, 0, -1, 0, 1, 2, *sum(POSITIONS, ()), 0, 1, 2)
        expected += pack('<I4f12fI', 0, 1, 0, 0, 1, *MODEL, 0xffffffff)
        self.assertEqual(self.run_write(scene), expected)
        with self.assertRaisesRegex(ValueError, 'lacks its frame parameters'):
            self.run_write(replace(scene, grass=None))
        with self.assertRaisesRegex(ValueError, 'formats or sampler'):
            self.run_write(replace(scene, textures=(mix, replace(gradient, clamp=False))))

    def test_grass_normal_wire_stores_original_signed_blocks(self):
        mix = Texture(1, 1, bytes((255, 0, 0, 255)))
        gradient = Texture(1, 1, bytes((64, 64, 64, 255)), True, True)
        block = bytes((127, 0, 0, 0, 0, 0, 0, 0, 129, 0, 0, 0, 0, 0, 0, 0))
        normal = Texture(4, 4, block, bc5_signed=True)
        mesh = replace(MESH, grass=GrassTextures(0, 1, 2))
        grass = GrassParameters((1, 0, 0, .5), (0, 0, 1, .5), (1, 1, 0, 0), (.2, .2, 0, .8), .4)
        scene = replace(SCENE, meshes=(mesh,), textures=(mix, gradient, normal), grass=grass)
        wire = self.run_write(scene)
        self.assertEqual(wire[:4], b'NXS9')
        self.assertIn(pack('<3I', 4, 4, 8) + block, wire)
        with self.assertRaisesRegex(ValueError, 'signed BC5'):
            self.run_write(replace(scene, meshes=(replace(mesh, grass=GrassTextures(0, 1, 0)),)))
        with self.assertRaisesRegex(ValueError, 'invalid texture bytes'):
            self.run_write(replace(scene, textures=(mix, gradient, replace(normal, rgba=block[:-1]))))

        edge = GrassEdgeParameters(1, (11, 22, 33), 0.5)
        colored = self.run_write(replace(scene, grass_edge=edge))
        self.assertEqual(colored[84:88], pack('<I', 6))
        self.assertEqual(colored[156:176], pack('<I4f', 1, 11, 22, 33, 0.5))
        with self.assertRaisesRegex(ValueError, 'edge texture'):
            self.run_write(replace(scene, grass_edge=replace(edge, texture=2)))
        with self.assertRaisesRegex(ValueError, 'edge eye'):
            self.run_write(replace(scene, grass_edge=replace(edge, eye=(11, 22, float('nan')))))

    def test_ordered_screen_sprites_append_to_color_scene(self):
        sprite = Sprite(0, (.125, .25, .5, 1), (0, .25, .5, .75), (1, 0, .25, .5))
        base = replace(SCENE, textures=(Texture(1, 1, bytes(4), clamp=True),))
        plain = self.run_write(base)
        self.assertEqual(self.run_write(replace(base, sprites=(sprite,))),
                         b'NXS7' + plain[4:] + pack('<2I12f', 1, 0, *sprite.rect, *sprite.uv, *sprite.rgba))
        for invalid in (replace(sprite, texture=1), replace(sprite, rect=(.5, 0, .25, 1)),
                        replace(sprite, uv=(0, 0, 1.01, 1)), replace(sprite, rgba=(0, 1, 1, float('nan')))):
            with self.assertRaisesRegex(ValueError, 'sprite'):
                self.run_write(replace(base, sprites=(invalid,)))

    def test_foliage_has_per_instance_ordinate_and_independent_texture_axes(self):
        gray = Texture(1, 1, bytes(4))
        gradient = Texture(1, 1, b'\x10\x20\x30\xff', srgb=True, clamp=True, repeat_v=True)
        mesh = replace(MESH, texcoords=((0, 0), (1, 0), (0, 1)), alpha_cutoff=.5, foliage=FoliageTextures(0, 1, 0))
        instance = replace(INSTANCE, foliage_v=.375)
        scene = replace(SCENE, meshes=(mesh,), textures=(gray, gradient), instances=(instance,))
        expected = pack('<4s4I16f2I', b'NXS8', 320, 240, 1, 1, *IDENTITY_4, 0, 2)
        expected += pack('<3I', 1, 1, 0) + gray.rgba + pack('<3I', 1, 1, 7) + gradient.rgba
        expected += pack('<I3If6I9f3I6f', 0, 3, 3, 0, .5, 0, 0, 0, 1, 2, 1,
                         *sum(POSITIONS, ()), 0, 1, 2, 0, 0, 1, 0, 0, 1)
        expected += pack('<I4f12fIfI', 0, 1, 0, 0, 1, *MODEL, 0xffffffff, .375, 0)
        self.assertEqual(self.run_write(scene), expected)
        with self.assertRaisesRegex(ValueError, 'foliage ordinate'):
            self.run_write(replace(scene, instances=(INSTANCE,)))
        with self.assertRaisesRegex(ValueError, 'foliage texture'):
            self.run_write(replace(scene, textures=(gray, replace(gradient, repeat_v=False))))


if __name__ == '__main__':
    unittest.main()
