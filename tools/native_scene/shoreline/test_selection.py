from importlib.util import find_spec
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import Mock, patch
from struct import pack_into
from tempfile import TemporaryDirectory
import unittest

from tools.native_scene.shoreline.selection import (
    SAVE_ACRE_OFFSET, decode_acre_parts, load_shoreline, pick_shoreline_acres, read_outside_acres,
)
from tools.native_scene.snapshot import WaterSurface


def table(*entries):
    data = bytearray(60 + 48 * len(entries))
    pack_into('<IIHBB4s', data, 0, len(entries), 48, 4, 1, 1, b'VSCB')
    for index, (key, name) in enumerate(entries):
        offset = 60 + index * 48
        pack_into('<I', data, offset, offset)
        pack_into('<H', data, offset + 12, key)
        data[offset + 14:offset + 14 + len(name)] = name.encode('ascii')
    return bytes(data)


class ShorelineTest(unittest.TestCase):
    def test_ocean_is_opt_in_and_keeps_authored_geometry(self):
        sand = SimpleNamespace(name='Sand', material='mSand', mesh_count=1)
        sea = SimpleNamespace(name='Sea', material='mSeaWave', mesh_count=1)
        sea_xlu = SimpleNamespace(name='SeaXlu', material='mSeaWaveXlu', mesh_count=1)
        reef = SimpleNamespace(name='Reef', material='mFldoutReef', mesh_count=1)
        foam = SimpleNamespace(name='Foam', material='mWaveFoam', mesh_count=1)
        geometry = SimpleNamespace(positions=((0, -4.11, 0), (1, -4, 0), (0, -4, 1)), indices=(0, 2, 1),
                                   texcoords=((0, 0), (1, 0), (0, 1)), texture_names=('mSand_Alb', 'mFldoutReef_Alb'))
        with TemporaryDirectory() as folder:
            game_root = Path(folder)
            table_dir = game_root / 'Bcsv'
            table_dir.mkdir()
            (table_dir / 'FieldOutsideParts.bcsv').write_bytes(table((11, 'FldOutS03')))
            package = 'tools.native_scene.shoreline.selection.'
            with (patch(package + 'read_outside_acres', return_value=(11, 11) + (0,) * 70),
                  patch(package + 'model_sections', return_value=(sand, sea, sea_xlu, reef, foam)),
                  patch(package + 'decode_geometry', return_value=geometry) as decode):
                default_meshes, default_instances, default_report = load_shoreline(game_root, game_root)
                self.assertEqual((len(default_meshes), len(default_instances), default_report['triangles']), (2, 4, 4))
                self.assertEqual(default_report['omitted_materials'], {'mSeaWave': 2, 'mSeaWaveXlu': 2, 'mWaveFoam': 2})

                decode.reset_mock()
                albedo = Mock()
                albedo.add.side_effect = (0, 1)
                meshes, instances, report = load_shoreline(game_root, game_root, include_ocean=True, albedo=albedo)
                self.assertEqual((len(meshes), len(instances), report['triangles']), (4, 8, 8))
                self.assertEqual(report['ocean'], {'meshes': 2, 'instances': 4, 'triangles': 4})
                self.assertEqual(report['omitted_materials'], {'mWaveFoam': 2})
                self.assertEqual(meshes[1].positions, geometry.positions)
                self.assertEqual([mesh.water for mesh in meshes], [None, WaterSurface.OCEAN, WaterSurface.OCEAN, None])
                self.assertEqual([mesh.texture for mesh in meshes], [0, None, None, 1])
                self.assertEqual(instances[7].model[3:12:4], (240, 0, 80))
                self.assertEqual(instances[7].rgba, (1, 1, 1, 1))
                self.assertEqual([call.args[3] for call in decode.call_args_list], ['Sand', 'Sea', 'SeaXlu', 'Reef'])

    def test_parts_and_real_acre_centers(self):
        parts = decode_acre_parts(table((11, 'FldOutS03'), (32, 'FldOutW03')))
        acres = [0] * 72
        acres[6 * 9 + 2] = 11
        acres[3 * 9 + 1] = 32
        selected = pick_shoreline_acres(acres, parts)
        self.assertEqual([(a.archive, a.translation) for a in selected],
                         [('FldOutW03', (240, 0, 560)), ('FldOutS03', (400, 0, 1040))])

    def test_table_rejects_truncation_duplicate_and_unsafe_name(self):
        for bad in (table((11, 'FldOutS03'))[:-1],
                    table((11, 'FldOutS03'), (11, 'FldOutW03')),
                    table((11, '../FldOutW03'))):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                decode_acre_parts(bad)

    def test_unknown_acre_cannot_silently_select_an_archive(self):
        with self.assertRaisesRegex(ValueError, 'outside acre'):
            pick_shoreline_acres([99] + [0] * 71, {})

    @unittest.skipUnless(find_spec('cryptography'), 'cryptography is needed for the save reader')
    def test_save_reads_misaligned_range_at_real_offset(self):
        from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes

        header = bytearray(0x300)
        pack_into('<II4H', header, 0, 0xA0002, 0xA0028, 2, 0, 2, 34)
        pack_into('<128I', header, 0x100, *range(128))
        key = bytes.fromhex('3ffba63e2161b410fd2989f036d9405f')
        initial_counter = int('738149c64609d55367e20dbf221f372a', 16)
        block_start = SAVE_ACRE_OFFSET & ~15
        counter = (initial_counter + block_start // 16).to_bytes(16, 'big')
        prefix = SAVE_ACRE_OFFSET - block_start
        clear = bytearray(prefix + 144)
        pack_into('<72H', clear, prefix, *range(72))
        encryptor = Cipher(algorithms.AES(key), modes.CTR(counter)).encryptor()
        with TemporaryDirectory() as folder:
            device_save = Path(folder)
            (device_save / 'mainHeader.dat').write_bytes(header)
            with (device_save / 'main.dat').open('wb') as stream:
                stream.seek(block_start)
                stream.write(encryptor.update(clear) + encryptor.finalize())
            self.assertEqual(read_outside_acres(device_save), tuple(range(72)))

    def test_save_parser_rejects_wrong_revision(self):
        with TemporaryDirectory() as folder:
            p = Path(folder)
            (p / 'mainHeader.dat').write_bytes(bytes(0x300))
            with (p / 'main.dat').open('wb') as stream:
                stream.truncate(SAVE_ACRE_OFFSET + 144)
            with self.assertRaisesRegex(ValueError, 'revision'):
                read_outside_acres(p)


if __name__ == '__main__':
    unittest.main()
