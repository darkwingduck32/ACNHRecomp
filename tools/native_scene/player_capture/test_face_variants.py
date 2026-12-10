from types import SimpleNamespace
import unittest

from .face_variants import authored_pairs, expression_tail


def eye_map(name, fmt, value):
    return SimpleNamespace(name=name, format=fmt, width=256, height=128, levels=9, tile_mode=0,
                           layers=1, depth=1, samples=1, mip_offsets=(5,), data=b'\0' * 5 + bytes([value]) * 32768)


class FaceVariantTests(unittest.TestCase):
    def test_pairs_each_albedo_with_its_own_mix(self):
        textures = (eye_map('mEye_Mix.1', 0x2001, 4), eye_map('mEye_Alb.0', 0x2006, 2),
                    eye_map('mEye_Mix.0', 0x2001, 3), eye_map('mEye_Alb.1', 0x2006, 2))
        first, second = authored_pairs(textures, 'mEye')
        self.assertEqual((first[0], second[0]), ('0', '1'))
        self.assertEqual(first[1][0], second[1][0])
        self.assertNotEqual(first[1][1], second[1][1])
        with self.assertRaisesRegex(ValueError, 'companion'):
            list(authored_pairs(textures[1:], 'mEye'))

    def test_manifest_rejects_a_variant_overlapping_a_base_slot(self):
        profile = {'texture_count': 5, 'eye_mesh': 2, 'eye': {'albedo_fingerprint': 11, 'mix_fingerprint': 13},
                   'expression_families': {'eye': [
                       {'mesh': 2, 'texture': 1, 'albedo_fingerprint': 11, 'mix_fingerprint': 13},
                       {'mesh': 9, 'texture': 4, 'albedo_fingerprint': 11, 'mix_fingerprint': 14}]}}
        self.assertEqual(expression_tail(profile, 9), (10, 4))
        profile['expression_families']['eye'][1]['mesh'] = 8
        with self.assertRaisesRegex(ValueError, 'variant ranges'):
            expression_tail(profile, 9)
