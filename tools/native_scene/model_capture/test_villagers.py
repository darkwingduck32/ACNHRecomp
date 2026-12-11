from pathlib import Path
from types import SimpleNamespace
from unittest import TestCase
from unittest.mock import patch

from tools.native_scene.model_capture.villagers import outfit_maps, packed_fingerprint


class VillagerOutfitTests(TestCase):
    def test_outfit_requires_both_bound_textures_in_one_opened_archive(self):
        def texture(name, data):
            return SimpleNamespace(name=name, tiled=lambda: data)

        color = texture('mTops_Alb', b'active color')
        opacity = texture('mTops_OP', b'active cutout')
        digests = packed_fingerprint(color), packed_fingerprint(opacity)
        archive_textures = {
            'TopsTexFirst': (color, texture('mTops_OP', b'other cutout')),
            'TopsTexSecond': (texture('mTops_Alb', b'other color'), opacity),
            'TopsTexThird': (color, opacity),
        }

        def list_textures(path):
            return archive_textures[Path(path).name.removesuffix('.Nin_NX_NVN.zs')]

        directory = Path.cwd().resolve()
        with (patch.object(Path, 'is_file', return_value=True),
              patch('tools.native_scene.model_capture.villagers.find_textures', side_effect=list_textures)):
            with self.assertRaisesRegex(ValueError, 'no opened outfit archive matches'):
                outfit_maps(directory, ('TopsTexFirst', 'TopsTexSecond'), color.name, opacity.name, digests)
            archive, maps = outfit_maps(directory, ('TopsTexThird', 'TopsTexFirst', 'TopsTexSecond'),
                                        color.name, opacity.name, digests)
        self.assertEqual(archive, 'TopsTexThird')
        self.assertEqual(maps, {directory / 'TopsTexThird.Nin_NX_NVN.zs': (color, opacity)})
