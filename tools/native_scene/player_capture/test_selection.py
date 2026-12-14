from dataclasses import replace
import struct
import unittest

from tools.native_scene.capture import Capture, Record
from tools.native_scene.player_capture.selection import equipment_roster, select_equipment, select_player


def payload(values):
    return struct.pack(f'<{len(values)}f', *values).ljust(128, b'\0')


def fixture():
    owner = Record(70, 0, 10, (1, 2, 3, 4, 0x63C208, 5),
                   payload((1, 0, 0, 100, 0, 1, 0, 15, 0, 0, 1, 200)))
    key = (1, 3, 6, 7, 8, 4)
    leaf = Record(71, 0, 10, key, (struct.pack('<4I', 1, 0, 1, 16) + b'CapHatMario0').ljust(128, b'\0'))
    pose = Record(72, 0, 10, key, payload((1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 100, 29, 200, 0)))
    return owner, leaf, pose


class SelectionTest(unittest.TestCase):
    def test_same_frame_owner_and_cap_pose_are_joined(self):
        item = select_player(Capture(10, fixture()))
        self.assertEqual(item.parts[0].name, 'CapHatMario0')
        self.assertEqual(item.parts[0].bones[0][3::4], (100, 29, 200))

    def test_packet_for_stale_owner_handle_is_rejected(self):
        owner, leaf, pose = fixture()
        stale = Record(72, 0, 10, (*pose.fields[:-1], 9), pose.words)
        with self.assertRaisesRegex(ValueError, 'owning player'):
            select_player(Capture(10, (owner, leaf, stale)))

    def test_registered_equipment_joins_full_resident_handle(self):
        owner, leaf, pose = fixture()
        gear = Record(74, 0, 10, (10, 11, 12, 13, 0x63C208, 14),
                      owner.words[:52] + struct.pack('<II', 4, 0x4984AD8) + owner.words[60:])
        key = (10, 12, 15, 16, 17, 13)
        part = Record(75, 0, 10, key, leaf.words)
        matrix = Record(76, 0, 10, key, pose.words)
        equipment, = select_equipment(Capture(10, (owner, gear, part, matrix)))
        self.assertEqual(equipment.kind, 'cap')
        self.assertEqual(equipment.assembly.parts[0].bones[0][3::4], (100, 29, 200))

    def test_hair_uses_the_complete_root_publication_palette(self):
        owner, leaf, pose = fixture()
        root = Record(74, 0, 10, (10, 11, 12, 13, 0x63C208, 14),
                      owner.words[:52] + struct.pack('<II', 4, 0x4984BE8) + owner.words[60:])
        earlier = replace(root, fields=(*root.fields[:4], 0x38D6DAC, root.fields[-1]))
        key = (10, 12, 15, 16, 17, 13)
        part = Record(75, 0, 10, key, leaf.words)
        final_pose = Record(76, 0, 10, key, pose.words)
        early_pose = replace(final_pose, words=payload(
            (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 100, 28, 200, 0)))
        packet = (owner, earlier, part, early_pose, root, part, final_pose)
        equipment, = select_equipment(Capture(10, packet))
        self.assertEqual(equipment.assembly.parts[0].bones[0][3::4], (100, 29, 200))
        with self.assertRaisesRegex(ValueError, 'same observation site'):
            select_equipment(Capture(10, (*packet, root, part, early_pose)))

    def test_roster_preserves_unknown_actor_type_but_rejects_stale_owner(self):
        owner, *_ = fixture()
        role = Record(78, 2, 10, (1, 4, 10, 13, 0x1234, 0xBDE8), bytes(128))
        self.assertEqual(equipment_roster(Capture(10, (owner, role))), ((0xBDE8, 0x1234),))
        stale = Record(78, 2, 10, (1, 7, 10, 13, 0x1234, 0xBDE8), bytes(128))
        with self.assertRaisesRegex(ValueError, 'owning resident'):
            equipment_roster(Capture(10, (owner, stale)))
