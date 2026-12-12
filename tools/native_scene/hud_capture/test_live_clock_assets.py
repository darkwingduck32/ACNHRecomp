"""Keep the streamed clock slot independent of the offline rasterizer."""
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest import TestCase
from unittest.mock import patch

from ..snapshot import Scene, Texture
from .atlas import ClockLabels
from .live_assets import add_clock_catalog


class LiveClockAssetsTest(TestCase):
    def test_runtime_profile_reserves_slot_without_baking_pixels(self):
        original = Texture(1, 1, b'\xff\xff\xff\xff')
        scene = Scene(1, 1, (0.,) * 16, (), (), (original,))
        labels = ClockLabels(('January',), ('Mon.',), ('AM', 'PM'), ':')
        with TemporaryDirectory() as directory:
            output = Path(directory)
            with (patch('tools.native_scene.hud_capture.live_assets.read_labels', return_value=labels),
                  patch('tools.native_scene.hud_capture.live_assets.clock_tint', return_value=(1.,) * 4),
                  patch('tools.native_scene.hud_capture.live_assets.build_clock_atlas',
                        side_effect=AssertionError('runtime clock called the offline rasterizer'))):
                updated, metadata = add_clock_catalog(scene, output, None, output, runtime=True)
            self.assertEqual(updated.textures, (original, Texture(1, 1, bytes(4))))
            self.assertEqual(metadata, {'clock_texture': 1, 'clock_locale': 'USen', 'clock_runtime': True})
            self.assertEqual((output / 'live-clock-atlas-slot.txt').read_text(encoding='ascii'), '1\n')
            header = (output / 'live_clock_catalog.h').read_text(encoding='ascii')
            self.assertIn('atlas_texture = 1;', header)
            self.assertIn('clock_glyphs(clock_layout::large_glyphs)', header)
