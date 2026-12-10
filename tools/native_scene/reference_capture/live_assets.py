"""Prepare resident flat ground or opaque terrain geometry from local BFRES assets."""
from argparse import ArgumentParser
from dataclasses import dataclass, replace
from hashlib import sha256
import json
from pathlib import Path
from struct import pack

from ..albedo import load_albedo
from ..bfres_geometry import decode_geometry, decode_single_mesh_sections
from ..normalize import asset_key
from ..snapshot import Instance, Mesh, Scene, WaterSurface, write_snapshot
from ..terrain_selection import OPAQUE_TERRAIN, TERRAIN_ARCHIVES, terrain_color


LIVE_EXTENT = (1280, 720)
IDENTITY = (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1)
MEMBER = 'output.bfres'
TERRAIN_ALBEDO = {('FldUnitCliff', 'mCliff'): 'mCliff_Alb', ('FldUnitRiver', 'mRiver'): 'mRiver_Alb',
                  ('FldUnitFall', 'mRiver2Cliff'): 'mCliff_Alb'}
FIELD_GRASS_ARCHIVE = 'FldProcGrass'
FIELD_GRASS_MATERIALS = frozenset(('mProcGrass', 'mProcGrassSnow'))
WATERFALL_ARCHIVE = 'FldUnitFall'
WATERFALL_MATERIALS = frozenset(('mRiver2Cliff', 'mWaterfall', 'mGrass', 'mProcGrass'))
WATERFALL_COLOR = (0.40, 0.66, 0.76, 1)


def archive_path(archive):
    return f'Model/{archive}.Nin_NX_NVN.zs'


@dataclass(frozen=True)
class TerrainSection:
    archive: str
    model: str
    shape: str
    material: str
    mesh: Mesh

    @property
    def asset(self):
        return dict(archive=archive_path(self.archive), member=MEMBER, model=self.model, shape=self.shape, mesh=0)

    @property
    def color(self):
        material = self.material
        if self.archive == WATERFALL_ARCHIVE:
            if material == 'mWaterfall':
                return WATERFALL_COLOR
            if material == 'mRiver2Cliff':
                material = 'mCliff'
        if self.archive in (FIELD_GRASS_ARCHIVE, WATERFALL_ARCHIVE) and material in FIELD_GRASS_MATERIALS:
            material = 'mGrass'
        result = terrain_color(self.archive, material, river_bed=True)
        if result is None:
            raise ValueError('unknown resident terrain material')
        return result

    @property
    def albedo(self):
        return TERRAIN_ALBEDO.get((self.archive, self.material))


def terrain_catalog(romfs, *, river_bed=False, field_grass=False, waterfalls=False):
    sections = []
    archives = TERRAIN_ARCHIVES | {FIELD_GRASS_ARCHIVE} if field_grass else TERRAIN_ARCHIVES
    if waterfalls:
        archives = archives | {WATERFALL_ARCHIVE}
    for archive in sorted(archives):
        if archive == FIELD_GRASS_ARCHIVE:
            materials = FIELD_GRASS_MATERIALS
        elif archive == WATERFALL_ARCHIVE:
            materials = WATERFALL_MATERIALS if field_grass else WATERFALL_MATERIALS - FIELD_GRASS_MATERIALS
        else:
            materials = {*OPAQUE_TERRAIN, 'mRiver'} if river_bed and archive == 'FldUnitRiver' else OPAQUE_TERRAIN
        for model, section, geometry in decode_single_mesh_sections(romfs / archive_path(archive), MEMBER, materials):
            water = WaterSurface.WATERFALL if archive == WATERFALL_ARCHIVE and section.material == 'mWaterfall' else None
            sections.append(TerrainSection(archive, model, section.name, section.material,
                                           Mesh(geometry.positions, geometry.indices, water=water)))
    return tuple(sections)


def resident_sections(catalog):
    sections = sorted(catalog, key=lambda section: asset_key(section.asset))
    if not sections or len({asset_key(section.asset) for section in sections}) != len(sections):
        raise ValueError('empty opaque terrain catalog or duplicate mesh')
    return sections


def base_ground_slot(catalog):
    matches = [index for index, section in enumerate(resident_sections(catalog))
               if (section.archive, section.model, section.shape) == ('FldUnit', 'Base_0', 'Base_0__mGrass')]
    if len(matches) != 1:
        raise ValueError('Expected one resident Base_0 grass section')
    return matches[0]


def field_grass_slots(catalog):
    return tuple(index for index, section in enumerate(resident_sections(catalog))
                 if section.archive == FIELD_GRASS_ARCHIVE)


def waterfall_slots(catalog):
    return tuple(index for index, section in enumerate(resident_sections(catalog))
                 if section.mesh.water == WaterSurface.WATERFALL)


def waterfall_bank_grass_slots(catalog):
    return tuple(index for index, section in enumerate(resident_sections(catalog))
                 if section.archive == WATERFALL_ARCHIVE and section.material in ('mGrass', 'mProcGrass'))


def mesh_bytes(mesh):
    header = pack('<2I', len(mesh.positions), len(mesh.indices))
    positions = b''.join(pack('<3f', *point) for point in mesh.positions)
    indices = pack(f'<{len(mesh.indices)}I', *mesh.indices)
    return header + positions + indices


def catalog_snapshot(catalog):
    sections = resident_sections(catalog)
    seed = Instance(0, sections[0].color, IDENTITY[:12])
    return Scene(*LIVE_EXTENT, IDENTITY, tuple(section.mesh for section in sections), (seed,))


def with_terrain_albedo(scene, catalog, romfs, untiler):
    meshes = list(scene.meshes)
    textures = list(scene.textures)
    slots = {}
    bound = set()
    source = romfs / archive_path('FldUnit')
    for index, section in enumerate(resident_sections(catalog)):
        name = section.albedo
        if name is None:
            continue
        geometry = decode_geometry(romfs / archive_path(section.archive), MEMBER, section.model, section.shape,
                                   with_texcoords=True)
        if (name not in geometry.texture_names or meshes[index] != section.mesh or
                (geometry.positions, geometry.indices) != (section.mesh.positions, section.mesh.indices)):
            raise ValueError(f'{section.shape} differs from its resident terrain geometry or albedo')
        if name not in slots:
            slots[name] = len(textures)
            textures.append(load_albedo(source, name, untiler))
        meshes[index] = replace(section.mesh, texcoords=geometry.texcoords, texture=slots[name])
        bound.add(index)
    instances = tuple(replace(instance, rgba=(1, 1, 1, 1)) if instance.mesh in bound else instance
                      for instance in scene.instances)
    return replace(scene, meshes=tuple(meshes), instances=instances, textures=tuple(textures))


def catalog_snapshot_bytes(catalog):
    scene = catalog_snapshot(catalog)
    header = pack('<4s4I16f', b'NXS1', scene.width, scene.height, len(scene.meshes), 1, *scene.view_projection)
    seed, = scene.instances
    return header + b''.join(map(mesh_bytes, scene.meshes)) + pack('<I16f', seed.mesh, *seed.rgba, *seed.model)


def catalog_fingerprint(catalog):
    section_table = [(asset_key(section.asset), section.color) for section in catalog]
    digest = sha256(catalog_snapshot_bytes(catalog))
    digest.update(json.dumps(section_table, separators=(',', ':')).encode('ascii'))
    return digest.hexdigest()


def write_catalog_assets(path, catalog):
    write_snapshot(path, catalog_snapshot(catalog))


def validate_catalog_assets(path, catalog):
    expected = catalog_snapshot_bytes(catalog)
    with path.open('rb') as stream:
        if stream.read(len(expected) + 1) != expected:
            raise ValueError('the live capture assets differ from the local opaque terrain catalog')
    return catalog_fingerprint(catalog)


def cpp_catalog(catalog, *, terrain_albedo=False):
    slots = {asset_key(section.asset): slot for slot, section in enumerate(resident_sections(catalog))}
    models = {}
    for section in catalog:
        models.setdefault((section.archive, section.model), []).append(section)
    sections = []
    model_table = []
    for (archive, model), group in models.items():
        model_table.append(f'    {{{json.dumps(archive)}, {json.dumps(model)}, '
                           f'{{terrain_sections + {len(sections)}, {len(group)}}}}},')
        for section in group:
            rgba = (1, 1, 1, 1) if terrain_albedo and section.albedo else section.color
            color = ', '.join(f'{float(value)}f' for value in rgba)
            sections.append(f'    {{{slots[asset_key(section.asset)]}, {{{color}}}}},')
    return '\n'.join((f'inline constexpr std::string_view terrain_catalog_fingerprint = "{catalog_fingerprint(catalog)}";',
                      f'inline constexpr uint32_t terrain_mesh_count = {len(slots)};',
                      'inline constexpr TerrainSection terrain_sections[] = {', *sections, '};',
                      'inline constexpr TerrainModel terrain_models[] = {', *model_table, '};', ''))


def base_mesh(romfs: Path) -> Mesh:
    geometry = decode_geometry(romfs / 'Model/FldUnit.Nin_NX_NVN.zs', 'output.bfres', 'Base_0', 'Base_0__mGrass')
    return Mesh(geometry.positions, geometry.indices)


def validate_base_assets(path: Path, romfs: Path) -> None:
    mesh = base_mesh(romfs)
    with path.open('rb') as stream:
        expected = pack('<4s3I', b'NXS1', *LIVE_EXTENT, 1)
        if stream.read(len(expected)) != expected:
            raise ValueError('the live capture requires one Base_0 mesh at its native extent')
        stream.seek(84)
        expected = mesh_bytes(mesh)
        if stream.read(len(expected)) != expected:
            raise ValueError('the live capture assets differ from the local Base_0 mesh')


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('romfs', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--terrain', action='store_true', help='Assemble the resident opaque terrain catalog')
    args = parser.parse_args()
    if args.terrain:
        write_catalog_assets(args.output, terrain_catalog(args.romfs))
        return
    mesh = base_mesh(args.romfs)
    # NXS1 requires a valid scene. The live renderer loads its extent and mesh table.
    seed = Instance(0, OPAQUE_TERRAIN['mGrass'], IDENTITY[:12])
    write_snapshot(args.output, Scene(*LIVE_EXTENT, IDENTITY, [mesh], [seed]))


if __name__ == '__main__':
    main()
