"""Recover ordinary river surface placements from matched pre-encoding observations."""
from collections import Counter
from dataclasses import dataclass
from math import isfinite
from struct import unpack_from

from ..snapshot import Mesh, WaterSurface


POSITIONS = ((0.0, 0.0, 0.0), (0.0, 0.0, 1.0),
             (1.0, 0.0, 0.0), (1.0, 0.0, 1.0))
STRIP = (2, 0, 3, 1)
TRIANGLES = (2, 0, 3, 3, 0, 1)
RIVER_MESH = Mesh(POSITIONS, TRIANGLES, water=WaterSurface.RIVER)
RIVER_COLOR = (0.17, 0.50, 0.81, 1.0)
SURFACE_SITES = (0x14B60F8, 0x14B64D4, 0x14B68B4, 0x14B6C94)


@dataclass(frozen=True)
class SurfaceTile:
    accepted: int
    published: int
    tile: tuple[int, int]
    height: float
    transform: tuple[float, ...]

    @property
    def bounds(self):
        x, z = (coord * 10.0 for coord in self.tile)
        return ((x, self.height, z), (x + 10.0, self.height, z + 10.0))


def select_surface(capture):
    """Return validated ordinary river tiles and per-reason omission counts."""
    published = {}
    tiles = []
    seen = set()
    omissions = Counter()
    for index, row in enumerate(capture.rows):
        if row.frame != capture.frame or row.kind not in (20, 21):
            continue
        owner, slot, site = row.fields[:3]
        key = (owner, slot)
        if row.kind == 20:
            if row.subtype != 0 or site != 0x14B1820:
                raise ValueError('unexpected water producer')
            published[key] = (index, row)
            continue
        if row.subtype >= len(SURFACE_SITES) or site != SURFACE_SITES[row.subtype]:
            raise ValueError('unexpected water consumer')
        x, z, height, active, surface_class, selector = unpack_from('<iifIII', row.words, 8)
        if surface_class != row.subtype or not active:
            raise ValueError('invalid accepted water record')
        mesh, mode, index_type = row.fields[3:]
        if surface_class or selector:
            omissions['other_surface_class_or_selector'] += 1
            continue
        if not mesh or (mode, index_type, row.word(10)) != (5, 2, 4):
            omissions['unsupported_mesh_layout'] += 1
            continue
        if key not in published:
            omissions['no_same_frame_producer'] += 1
            continue
        source_index, source = published[key]
        transform = source.floats(0, 12)
        expected = (10.0, 0.0, 0.0, x * 10.0,
                    0.0, 1.0, 0.0, height,
                    0.0, 0.0, 10.0, z * 10.0)
        if source.fields[3] != 4 or not isfinite(height) or transform != expected:
            omissions['producer_layout_or_transform_mismatch'] += 1
            continue
        if transform in seen:
            omissions['repeated_transform'] += 1
            continue
        seen.add(transform)
        tiles.append(SurfaceTile(index, source_index, (x, z), height, transform))
    return tiles, dict(omissions)
