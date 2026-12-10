"""Select authored shoreline geometry from a local ACNH 3.0.3 copied save."""
from collections import Counter
from dataclasses import dataclass, replace
from pathlib import Path
import re
from struct import Struct, unpack_from

from ..albedo import AlbedoCatalog
from ..bfres_geometry import decode_geometry, model_sections
from ..snapshot import Instance, Mesh, Scene, WaterSurface


ACRES_WIDE = 9
ACRES_HIGH = 8
ACRE_SPACING = 160
SAVE_ACRE_OFFSET = 0x32FAAC
SAVE_ACRE_ARRAY = Struct(f'<{ACRES_WIDE * ACRES_HIGH}H')
SAVE_HEADER_TAG = (0xA0002, 0xA0028, 2, 0, 2, 34)
SAVE_BLOCK_SIZE = 16
PART_FIELDS = Struct('<IIHBB4s')
PART_ROW_OFFSET = 60
PART_ROW_SIZE = 48
PART_NAME = re.compile(rb'FldOut[A-Za-z0-9_]+')
OCEAN_MATERIALS = ('mSeaWave', 'mSeaWaveXlu')
OCEAN_COLOR = (0.12, 0.42, 0.62, 1.0)
COLORS = {
    'mSand': (0.82, 0.72, 0.52, 1.0),
    'mBeach': (0.73, 0.63, 0.44, 1.0),
    'mSandStone': (0.69, 0.62, 0.48, 1.0),
    'mGrass': (0.43, 0.64, 0.25, 1.0),
    'mFldoutReef': (0.45, 0.47, 0.52, 1.0),
    'mFldoutSeaReef': (0.45, 0.47, 0.52, 1.0),
    'mFldOutBridge': (0.65, 0.53, 0.39, 1.0),
}
ALBEDOS = {
    'mSand': 'mSand_Alb',
    'mBeach': 'mSand_Alb',
    'mSandStone': 'mSandStone_Alb',
    'mFldoutReef': 'mFldoutReef_Alb',
    'mFldoutSeaReef': 'mFldoutSeaReef_Alb',
    'mFldOutBridge': 'mFldOutBridge_Alb',
}


def _key_material(words, offset):
    state = []
    seed = words[words[offset] & 127]
    for index in range(1, 5):
        seed = (0x6C078965 * (seed ^ (seed >> 30)) + index) & 0xFFFFFFFF
        state.append(seed)
    skip = 2 * ((words[words[offset + 1] & 127] & 15) + 1)
    result = bytearray()
    a, b, c, d = state
    for index in range(skip + SAVE_BLOCK_SIZE):
        t = a ^ ((a << 11) & 0xFFFFFFFF)
        a, b, c, d = b, c, d, t ^ (t >> 8) ^ d ^ (d >> 19)
        if index >= skip:
            result.append(d >> 24)
    return bytes(result)


def read_outside_acres(device_save: Path) -> tuple[int, ...]:
    """Read only the grid and key-source blocks from a copied 3.0.3 save pair."""
    with (device_save / 'mainHeader.dat').open('rb') as stream:
        header = stream.read(0x300)
    if len(header) != 0x300 or unpack_from('<II4H', header) != SAVE_HEADER_TAG:
        raise ValueError('unsupported ACNH main save header revision')
    words = unpack_from('<128I', header, 0x100)
    start = SAVE_ACRE_OFFSET // SAVE_BLOCK_SIZE * SAVE_BLOCK_SIZE
    prefix = SAVE_ACRE_OFFSET - start
    with (device_save / 'main.dat').open('rb') as stream:
        stream.seek(start)
        encrypted = stream.read(prefix + SAVE_ACRE_ARRAY.size)
    if len(encrypted) != prefix + SAVE_ACRE_ARRAY.size:
        raise ValueError('truncated ACNH main save acreage')
    try:
        from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes
    except ImportError as error:
        raise RuntimeError('shoreline save parsing requires the Python cryptography package') from error
    counter = (int.from_bytes(_key_material(words, 2), 'big') + start // SAVE_BLOCK_SIZE) % (1 << 128)
    cipher = Cipher(algorithms.AES(_key_material(words, 0)), modes.CTR(counter.to_bytes(SAVE_BLOCK_SIZE, 'big')))
    decryptor = cipher.decryptor()
    clear = decryptor.update(encrypted) + decryptor.finalize()
    return SAVE_ACRE_ARRAY.unpack_from(clear, prefix)


def outside_fingerprint(device_save: Path) -> str:
    return shore_layout_fingerprint(read_outside_acres(device_save))


def shore_layout_fingerprint(acres) -> str:
    from hashlib import sha256

    return sha256(SAVE_ACRE_ARRAY.pack(*acres)).hexdigest()


def decode_acre_parts(data: bytes) -> dict[int, str]:
    """Read the exterior part selector and archive basename from FieldOutsideParts.bcsv."""
    if len(data) < PART_ROW_OFFSET:
        raise ValueError('truncated FieldOutsideParts BCSV')
    count, stride, fields, endian, version, magic = PART_FIELDS.unpack_from(data)
    if (stride, fields, endian, version, magic) != (PART_ROW_SIZE, 4, 1, 1, b'VSCB'):
        raise ValueError('unsupported FieldOutsideParts BCSV layout')
    if PART_ROW_OFFSET + count * stride != len(data):
        raise ValueError('FieldOutsideParts BCSV size mismatch')
    parts = {}
    for start in range(PART_ROW_OFFSET, len(data), stride):
        row_offset = unpack_from('<I', data, start)[0]
        key = unpack_from('<H', data, start + 12)[0]
        name, delimiter, _ = data[start + 14:start + stride].partition(b'\0')
        if row_offset != start or not delimiter or not PART_NAME.fullmatch(name) or not key or key in parts:
            raise ValueError('invalid FieldOutsideParts BCSV entry')
        parts[key] = name.decode('ascii')
    return parts


@dataclass(frozen=True)
class Acre:
    column: int
    row: int
    part: int
    archive: str

    @property
    def translation(self):
        return (self.column * ACRE_SPACING + ACRE_SPACING // 2, 0,
                self.row * ACRE_SPACING + ACRE_SPACING // 2)


def pick_shoreline_acres(acre_ids, parts) -> tuple[Acre, ...]:
    if len(acre_ids) != ACRES_WIDE * ACRES_HIGH:
        raise ValueError('expected a 9 by 8 outside acre grid')
    placed = []
    for index, part in enumerate(acre_ids):
        if part == 0:  # The interior's terrain comes from its own tile records.
            continue
        if part not in parts:
            raise ValueError(f'unknown outside acre selector {part}')
        placed.append(Acre(index % ACRES_WIDE, index // ACRES_WIDE, part, parts[part]))
    return tuple(placed)


def load_shoreline(device_save: Path, game_root: Path, *,
                   include_ocean: bool = False, albedo: AlbedoCatalog | None = None) -> tuple[list[Mesh], list[Instance], dict]:
    return load_layout_shoreline(read_outside_acres(device_save), game_root,
                                 include_ocean=include_ocean, albedo=albedo)


def load_layout_shoreline(acres, game_root: Path, *, include_ocean=False, albedo=None):
    """Return authored shoreline meshes and placements for current outside acres."""
    parts = decode_acre_parts((game_root / 'Bcsv/FieldOutsideParts.bcsv').read_bytes())
    placements = pick_shoreline_acres(acres, parts)
    colors = {**COLORS, **dict.fromkeys(OCEAN_MATERIALS, OCEAN_COLOR)} if include_ocean else COLORS
    texture_archive = game_root / 'Model/FldUnit.Nin_NX_NVN.zs'
    meshes = []
    instances = []
    definitions = {}
    supported = Counter()
    omitted = Counter()
    mesh_counts = Counter()
    triangle_counts = Counter()
    for acre in placements:
        name = acre.archive
        if name not in definitions:
            archive = game_root / 'Model' / f'{name}.Nin_NX_NVN.zs'
            sections = model_sections(archive, 'output.bfres', name)
            mesh_entries = []
            omitted_sections = []
            for section in sections:
                if section.material not in colors or section.mesh_count != 1:
                    omitted_sections.append(section.material)
                    continue
                albedo_name = ALBEDOS.get(section.material) if albedo is not None else None
                geometry = decode_geometry(archive, 'output.bfres', name, section.name,
                                           with_texcoords=bool(albedo_name))
                texture = None
                if albedo_name is not None:
                    if albedo_name not in geometry.texture_names:
                        raise ValueError(f'{name}/{section.name} does not reference {albedo_name}')
                    texture = albedo.add(texture_archive, albedo_name)
                mesh_entries.append((len(meshes), section.material))
                water = WaterSurface.OCEAN if section.material in OCEAN_MATERIALS else None
                meshes.append(Mesh(geometry.positions, geometry.indices,
                                   geometry.texcoords if texture is not None else (), texture, water=water))
                mesh_counts[section.material] += 1
            definitions[name] = (mesh_entries, omitted_sections)
        mesh_entries, omitted_sections = definitions[name]
        omitted.update(omitted_sections)
        x, y, z = acre.translation
        transform = (1, 0, 0, x, 0, 1, 0, y, 0, 0, 1, z)
        for mesh, material in mesh_entries:
            color = (1, 1, 1, 1) if meshes[mesh].texture is not None else colors[material]
            instances.append(Instance(mesh, color, transform))
            supported[material] += 1
            triangle_counts[material] += len(meshes[mesh].indices) // 3
    report = dict(grid=[ACRES_WIDE, ACRES_HIGH], placed_acres=len(placements),
                  meshes=len(meshes), instances=len(instances), triangles=sum(triangle_counts.values()),
                  materials=dict(supported), omitted_materials=dict(omitted))
    if include_ocean:
        report['ocean'] = dict(meshes=sum(mesh_counts[name] for name in OCEAN_MATERIALS),
                               instances=sum(supported[name] for name in OCEAN_MATERIALS),
                               triangles=sum(triangle_counts[name] for name in OCEAN_MATERIALS))
    return meshes, instances, report


def append_shoreline(scene: Scene, device_save: Path, game_root: Path, *, untiler: Path | None = None):
    albedo = AlbedoCatalog(untiler) if untiler is not None else None
    meshes, instances, report = load_shoreline(device_save, game_root, include_ocean=True, albedo=albedo)
    textures = list(scene.textures)
    if albedo is not None:
        slots = []
        for texture in albedo.textures:
            if texture not in textures:
                textures.append(texture)
            slots.append(textures.index(texture))
        meshes = [replace(mesh, texture=slots[mesh.texture]) if mesh.texture is not None else mesh for mesh in meshes]
    start = len(scene.meshes)
    placed = tuple(replace(instance, mesh=start + instance.mesh) for instance in instances)
    return replace(scene, meshes=(*scene.meshes, *meshes), textures=tuple(textures)), placed, report
