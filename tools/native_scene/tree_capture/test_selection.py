import struct
import unittest

from tools.native_scene.capture import Capture, Record
from tools.native_scene.tree_capture.selection import select_foreground, select_trees


def row(name=b'PltTreeOak4', model=3, x=40, frame=10):
    matrix = (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, x, 15, 60, 0)
    words = struct.pack('<16f', *matrix) + name.ljust(32, b'\0') + bytes(32)
    return Record(60, 0, frame, (model, 4, 5, 0x38D6DAC, 0, 0), words)


class TreeSelectionTest(unittest.TestCase):
    def test_exact_variant_and_world_matrix(self):
        items = select_trees(Capture(10, (row(), row(), row(frame=11), row(b'PltTreeOak4Node', model=8))))
        self.assertEqual([(item.name, item.world[3::4]) for item in items], [('PltTreeOak4', (40, 15, 60))])

    def test_multiple_positions_for_same_leaf_are_excluded(self):
        self.assertEqual(select_trees(Capture(10, (row(), row(x=41)))), ())

    def test_foreground_uses_registered_position(self):
        words = struct.pack('<2i2I3f2I3f', 7, 11, 0, 0, 40, 15, 60, 0, 0, 40, 16, 60).ljust(128, b'\0')
        record = Record(62, 0, 10, (1, 2, 60000, 0x10D79E0, 7, 1), words)
        trees = select_foreground(Capture(10, (record, record)), {60000: 'PltTreeOak4'})
        self.assertEqual([(tree.name, tree.cell, tree.position) for tree in trees],
                         [('PltTreeOak4', (7, 11), (40, 16, 60))])
        self.assertIsNone(trees[0].world)
        pose = Record(64, 0, 10, record.fields, struct.pack('<13f', 1, 0, 0, 40, 0, 1, 0, 16,
                                                             0, 0, 1, 60, 1).ljust(128, b'\0'))
        trees = select_foreground(Capture(10, (record, pose)), {60000: 'PltTreeOak4'})
        self.assertEqual(trees[0].world[3::4], (40, 16, 60))

    def test_foliage_row_belongs_to_current_registered_oak_pose(self):
        fields = (1, 2, 60000, 0x10D79E0, 7, 1)
        words = bytearray(128)
        struct.pack_into('<2i', words, 0, 7, 11)
        struct.pack_into('<3f', words, 36, 40, 16, 60)
        struct.pack_into('<f', words, 80, 0.375)
        record = Record(62, 0, 10, fields, bytes(words))
        transform = struct.pack('<13f', 1, 0, 0, 40, 0, 1, 0, 16,
                                0, 0, 1, 60, 1).ljust(128, b'\0')
        pose = Record(64, 0, 10, fields, transform)
        other_frame = Record(64, 0, 11, fields, transform)
        labels = {60000: 'PltTreeOak4'}
        self.assertEqual(select_foreground(Capture(10, (record, pose)), labels)[0].foliage_row, 0.375)
        self.assertIsNone(select_foreground(Capture(10, (record, other_frame)), labels)[0].foliage_row)
        struct.pack_into('<f', words, 80, 1.015625)
        wrapped = Record(62, 0, 10, fields, bytes(words))
        self.assertEqual(select_foreground(Capture(10, (wrapped, pose)), labels)[0].foliage_row, 1.015625)
        conflict = select_foreground(Capture(10, (record, wrapped, pose)), labels)[0]
        self.assertIsNone(conflict.foliage_row)
        self.assertEqual(conflict.world[3::4], (40, 16, 60))
        struct.pack_into('<f', words, 80, float('nan'))
        invalid = Record(62, 0, 10, fields, bytes(words))
        self.assertIsNone(select_foreground(Capture(10, (invalid, pose)), labels)[0].foliage_row)
