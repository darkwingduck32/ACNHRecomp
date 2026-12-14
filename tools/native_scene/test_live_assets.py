from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

from tools.native_scene.reference_capture.live_assets import LIVE_EXTENT, validate_base_assets
from tools.native_scene.snapshot import Instance, Mesh, Scene, write_snapshot


class LiveAssetsTests(unittest.TestCase):
    @patch('tools.native_scene.reference_capture.live_assets.base_mesh')
    def test_wrong_mesh_at_slot_zero_is_rejected(self, base_mesh):
        identity = (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1)
        placement = Instance(0, (1, 1, 1, 1), identity[:12])
        positions = ((0, 0, 0), (1, 0, 0), (0, 0, 1))
        base_mesh.return_value = Mesh(positions, (0, 1, 2))
        with TemporaryDirectory() as temp:
            output = Path(temp) / 'mesh.nxs'
            write_snapshot(output, Scene(*LIVE_EXTENT, identity, [base_mesh.return_value], [placement]))
            validate_base_assets(output, Path(temp))
            write_snapshot(output, Scene(*LIVE_EXTENT, identity, [Mesh(positions, (0, 2, 1))], [placement]))
            with self.assertRaisesRegex(ValueError, 'differ from the local Base_0 mesh'):
                validate_base_assets(output, Path(temp))
