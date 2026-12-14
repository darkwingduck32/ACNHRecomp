from pathlib import Path
from struct import unpack
import unittest

import numpy as np

from tools.native_scene.world_ao.inputs import WorldAoParameters, base_geometry
from tools.native_scene.world_ao.reference import project, render
from tools.native_scene.world_ao.verify import fnv_index


IDENTITY_VIEW = (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0)
IDENTITY_PROJECTION = (*IDENTITY_VIEW, 0, 0, 0, 1)


class WorldAoTests(unittest.TestCase):
    def test_linear_drum_shift_keeps_the_authored_height_varying(self):
        parameters = WorldAoParameters(IDENTITY_VIEW, IDENTITY_PROJECTION, (0, 0, 0, 0), -0.5, 0.5, 0.25)
        clip, height = project(parameters, [(0.25, -0.25, 0.5)], [IDENTITY_VIEW])
        np.testing.assert_array_equal(clip, [[[0.25, 0.25, 0.625, 1.0]]])
        np.testing.assert_array_equal(height, [[-0.25]])
        self.assertEqual(unpack('<4f', parameters.uniform_bytes()[128:]), (-0.5, 0.5, 0.25, 0.0))

    def test_wave_moves_projected_vertices_in_both_axes(self):
        parameters = WorldAoParameters(IDENTITY_VIEW, IDENTITY_PROJECTION, (1, .5, 1, .75), 0, 1, 0)
        clip, height = project(parameters, [(0, 0, 0)], [IDENTITY_VIEW])
        np.testing.assert_array_equal(clip, [[[0.25, 0, 0.6875, 1]]])
        np.testing.assert_array_equal(height, [[0]])

    def test_signed_height_and_depth_reject_the_farther_quad(self):
        view = (1, 0, 0, 0, 0, 0, 1, 0, 0, -1, 0, 0)
        parameters = WorldAoParameters(view, IDENTITY_PROJECTION, (0, 0, 0, 0), 0, 0, 0.75)
        models = [IDENTITY_VIEW, (*IDENTITY_VIEW[:7], 0.5, *IDENTITY_VIEW[8:])]
        positions = [(-0.5, 0, -0.5), (0.5, 0, -0.5), (-0.5, 0, 0.5), (0.5, 0, 0.5)]
        args = (parameters, positions, [0, 1, 2, 1, 3, 2])
        outputs = render(*args, models, 8, 8)
        color, depth, coverage = outputs
        self.assertEqual(int(coverage.sum()), 16)
        self.assertEqual(float(depth[3, 3]), 0.25)
        self.assertEqual(tuple(color[3, 3]), (np.float16(-0.35), 0, 0, 1))
        for output, reverse in zip(outputs, render(*args, models[::-1], 8, 8), strict=True):
            np.testing.assert_array_equal(output, reverse)

    def test_local_base_geometry_has_a_single_stable_index_digest(self):
        romfs = Path(__file__).resolve().parents[3] / 'private/game/romfs'
        if not (romfs / 'Model/FldUnit.Nin_NX_NVN.zs').is_file():
            self.skipTest('local FldUnit archive unavailable')
        positions, indices = base_geometry(romfs)
        self.assertEqual(len(positions), 4)
        self.assertEqual(fnv_index(indices), 0x76654A029AF52D66)
