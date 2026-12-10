"""Verify the optional vertex-coverage trailer without changing legacy snapshots."""
from dataclasses import replace
from pathlib import Path
from struct import pack
from tempfile import TemporaryDirectory
import unittest

from tools.native_scene.snapshot import Instance, Mesh, Scene, Texture, write_snapshot


class VertexCoverageTests(unittest.TestCase):
    def test_vertex_coverage_preserves_fractional_weights_and_front_face_selection(self):
        basis = (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0)
        hair = Mesh(((0, 0, 0), (1, 0, 0), (0, 1, 0)), (0, 1, 2), ((0, 0), (1, 0), (0, 1)), 0, .5,
                    vertex_coverage=(0, .25, 1), front_faces_only=True)
        scene = Scene(32, 32, (*basis, 0, 0, 0, 1), (hair,), (Instance(0, (1, 1, 1, 1), basis),),
                      (Texture(1, 1, bytes(4)),))
        with TemporaryDirectory() as directory:
            path = Path(directory) / 'hair.nxs'
            write_snapshot(path, scene)
            wire = path.read_bytes()
            self.assertEqual(wire[:4], b'NXSC')
            self.assertEqual(wire[-32:], pack('<5I3f', 0, 0, 1, 0, 1, 0, .25, 1))
            for mesh in (replace(hair, vertex_coverage=(1, 1)), replace(hair, alpha_cutoff=None)):
                with self.assertRaisesRegex(ValueError, 'vertex coverage'):
                    write_snapshot(path, replace(scene, meshes=(mesh,)))
