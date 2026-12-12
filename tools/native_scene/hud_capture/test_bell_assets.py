import unittest
from pathlib import Path

from . import bell_assets


class BellAssetTests(unittest.TestCase):
    def test_stock_parts_and_texture_bindings(self):
        romfs = Path('private/game/romfs')
        if not romfs.is_dir():
            self.skipTest('verified local ROMFS unavailable')
        result = bell_assets.read_bell_layout(romfs)
        self.assertEqual(result['part'], 'LBellCounterRT')
        self.assertEqual(result['font'], 'SystemB_00.fcpx')
        self.assertEqual(result['amount_color'], (255, 241, 195, 255))
        self.assertEqual(result['art']['P_Icon_00']['texture'], 'IconBell^w')
        self.assertEqual(result['art']['W_BaseStripe_00']['texture'], 'PocketMenuBellBaseCorner^s')

    def test_amount_uses_formatted_ascii_with_optional_grouping(self):
        for valid in ('0', '44,980', '999,999,999', '777'):
            self.assertEqual(bell_assets.amount_text(valid), valid)
        for invalid in ('', ' 44,980', '44,98', '0,000', '1000000000', 'x', '１２３'):
            with self.assertRaises(ValueError):
                bell_assets.amount_text(invalid)
