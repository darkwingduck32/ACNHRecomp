"""Join one generation-checked local player assembly to same-frame model palettes."""
from dataclasses import dataclass, replace
from math import isfinite
import re

from ..house_capture.door import world_matrix
from ..capture import Capture


_NAME = re.compile(rb'[A-Za-z0-9_.-]{1,63}')
_GEAR_SLOTS = (0xBDD0, 0xBDE0, 0xBDE8, 0xBDF0, 0x1480, 0xBE10)


@dataclass(frozen=True)
class Part:
    name: str
    bone_count: int
    attach_parent: int
    attach_bone: int
    flags: int
    bones: tuple[tuple[float, ...], ...]


@dataclass(frozen=True)
class Player:
    world: tuple[float, ...]
    parts: tuple[Part, ...]


@dataclass(frozen=True)
class Equipment:
    kind: str
    assembly: Player
    item_words: tuple[int, int] | None = None
    actor_type: int | None = None
    slot: int | None = None


def select_player(capture):
    owner = None
    leaves = {}
    palettes = {}
    rows = [row for row in capture.rows if row.frame == capture.frame and 70 <= row.kind <= 73]
    for row in rows:
        if row.kind == 73:
            raise ValueError('player capture exceeded its frame limit')
        if row.kind == 70:
            actor, body, assembly, handle, site, component = row.fields
            matrix = row.floats(0, 12)
            if row.subtype or site != 0x63C208 or not all((actor, body, assembly, handle, component)):
                raise ValueError('invalid owning player observation')
            if not all(map(isfinite, matrix)):
                raise ValueError('nonfinite player world matrix')
            observed = (row.fields, matrix)
            if owner is not None and owner != observed:
                raise ValueError('owning player or root pose changed in the selected frame')
            owner = observed
    if owner is None:
        raise ValueError('no owning player observation in the selected frame')
    (actor, _, assembly, handle, *_), matrix = owner
    for row in rows:
        if row.kind not in (71, 72):
            continue
        current_actor, current_assembly, model, resource, skeleton, current_handle = row.fields
        if (current_actor, current_assembly, current_handle) != (actor, assembly, handle):
            raise ValueError('model record does not match the owning player')
        if not model or not resource:
            raise ValueError('invalid player model identity')
        if row.kind == 71:
            name = row.words[16:80].partition(b'\0')[0]
            bone_count, parent, bone, flags = (row.word(i) for i in range(4))
            if not _NAME.fullmatch(name) or row.subtype >= 32 or bool(skeleton) != bool(bone_count):
                raise ValueError('invalid player model metadata')
            part = (row.subtype, name.decode('ascii'), bone_count, parent, bone, flags)
            if (previous := leaves.get(row.fields)) is not None and previous != part:
                raise ValueError('player model attachment changed in the selected frame')
            leaves[row.fields] = part
        else:
            if not skeleton or row.subtype >= 64:
                raise ValueError('invalid player bone observation')
            bones = palettes.setdefault(row.fields, {})
            transform = world_matrix(row.floats(0, 16))
            if (prior := bones.get(row.subtype)) is not None and prior != transform:
                raise ValueError('player bone changed during the selected frame')
            bones[row.subtype] = transform
    if palettes.keys() - leaves.keys():
        raise ValueError('player bone palettes without a named model')
    parts = []
    for key, (_, name, count, parent, bone, flags) in sorted(leaves.items(), key=lambda item: item[1][0]):
        bones = palettes.get(key, {})
        if bones and set(bones) != set(range(count)):
            raise ValueError('incomplete player palette')
        parts.append(Part(name, count, parent, bone, flags, tuple(bones[i] for i in range(len(bones)))))
    return Player(matrix, tuple(parts))


def select_equipment(capture):
    """Join published garments to the already observed local resident generation."""
    kinds = {0x4984AD8: 'cap', 0x4985068: 'tops', 0x4974CA0: 'tops',
             0x49849C8: 'bottoms', 0x4984BE8: 'hair'}
    select_player(capture)
    resident, = {row.fields[3] for row in capture.rows if row.frame == capture.frame and row.kind == 70}
    slots = {}
    for row in capture.rows:
        if row.frame != capture.frame or row.kind != 78:
            continue
        _, handle, actor, equipment_handle, actor_type, slot = row.fields
        if handle == resident and slot in _GEAR_SLOTS:
            slots.setdefault((actor, equipment_handle, actor_type), set()).add(slot)
    snapshots = {}
    for row in capture.rows:
        if row.frame != capture.frame or not 74 <= row.kind <= 77:
            continue
        if row.kind == 77:
            raise ValueError('equipment capture exceeded its frame limit')
        actor = row.fields[0]
        if row.kind == 74:
            if row.word(13) != resident or row.word(14) not in kinds:
                raise ValueError('equipment did not match the owning resident')
            site = row.fields[4]
            if site != 0x63C208 and (site != 0x38D6DAC or kinds[row.word(14)] == 'cap'):
                raise ValueError('invalid equipment pose observation site')
            canonical = replace(row, kind=70, fields=(*row.fields[:4], 0x63C208, row.fields[5]))
            observations = snapshots.setdefault(actor, [])
            if observations and observations[0][1] != canonical:
                raise ValueError('equipment owner or root pose changed in the selected frame')
            observations.append((site, canonical, []))
        else:
            observations = snapshots.get(actor)
            if not observations:
                raise ValueError('equipment data without a matching owner')
            observations[-1][2].append(replace(row, kind=row.kind-4))
    equipment = []
    for observations in snapshots.values():
        poses = {}
        for site, owner, models in observations:
            pose = select_player(Capture(capture.frame, (owner, *models)))
            if (prior := poses.get(site)) is not None and prior != pose:
                raise ValueError('equipment pose changed at the same observation site')
            poses[site] = pose
        kind = kinds[owner.word(14)]
        if len(poses) > 1 and kind != 'hair':
            raise ValueError('unexpected second equipment pose observation site')
        # The hair root publisher follows its skeleton evaluator. Use one complete palette.
        pose = poses[0x63C208] if 0x63C208 in poses else poses[0x38D6DAC]
        item = (owner.word(15), owner.word(16)) if owner.word(17) == 1 else None
        actor_type = owner.word(14)
        registered = slots.get((owner.fields[0], owner.fields[3], actor_type), set())
        slot = next(iter(registered)) if len(registered) == 1 else None
        equipment.append(Equipment(kind, pose, item, actor_type, slot))
    return tuple(equipment)


def equipment_roster(capture):
    """Return the active slot offsets and actor types observed in the selected frame."""
    select_player(capture)
    resident, = {(row.fields[0], row.fields[3]) for row in capture.rows
                 if row.frame == capture.frame and row.kind == 70}
    entries = {}
    for row in capture.rows:
        if row.frame != capture.frame or row.kind != 78:
            continue
        actor, handle, item, item_handle, item_type, offset = row.fields
        if (actor, handle) != resident:
            raise ValueError('equipment slot did not match the owning resident')
        if (not item or not item_handle or not item_type or row.subtype >= len(_GEAR_SLOTS)
                or offset != _GEAR_SLOTS[row.subtype]):
            raise ValueError('invalid native equipment roster slot')
        entry = (item, item_handle, item_type)
        if (prior := entries.get(offset)) is not None and prior != entry:
            raise ValueError('equipment roster changed in the selected frame')
        entries[offset] = entry
    return tuple((offset, entry[2]) for offset, entry in entries.items())
