"""Write an owned little-endian scene snapshot for the native renderer."""
from dataclasses import dataclass
from enum import IntEnum
from math import isfinite
from pathlib import Path
from struct import pack, unpack
from tempfile import NamedTemporaryFile
from typing import Sequence

MAX_SNAPSHOT_TEXTURES = 1024


@dataclass(frozen=True)
class DrumParameters:
    wave: Sequence[float]  # X frequency, X amplitude, Z frequency, Z amplitude.
    drum: Sequence[float]  # Angle, Z offset, intensity, radius base.


@dataclass(frozen=True)
class Texture:
    width: int
    height: int
    rgba: bytes
    srgb: bool = False
    clamp: bool = False
    repeat_v: bool = False  # Use repeat on V while clamping U.
    bc5_signed: bool = False  # In this format rgba holds the original block bytes.


@dataclass(frozen=True)
class GrassTextures:
    mix: int
    gradient: int
    normal: int | None = None


@dataclass(frozen=True)
class FoliageTextures:
    gray: int
    gradient: int
    opacity: int | None = None


@dataclass(frozen=True)
class GrassParameters:
    project_u: Sequence[float]
    project_v: Sequence[float]
    uv0: Sequence[float]
    uv1: Sequence[float]
    season: float

@dataclass(frozen=True)
class GrassEdgeParameters:
    texture: int
    eye: Sequence[float]
    ratio: float



@dataclass(frozen=True)
class SkinInfluence:
    joints: Sequence[int]
    weights: Sequence[int]

class WaterSurface(IntEnum):
    RIVER = 1
    OCEAN = 2
    WATERFALL = 3
    OCEAN_TRANSLUCENT = 4


@dataclass(frozen=True)
class Mesh:
    positions: Sequence[Sequence[float]]
    indices: Sequence[int]
    texcoords: Sequence[Sequence[float]] = ()
    texture: int | None = None
    alpha_cutoff: float | None = None
    skin: Sequence[SkinInfluence] = ()
    joint_count: int = 0
    grass: GrassTextures | None = None
    foliage: FoliageTextures | None = None
    water: WaterSurface | None = None
    alpha_blend: bool = False
    vertex_coverage: Sequence[float] = ()
    front_faces_only: bool = False


@dataclass(frozen=True)
class Instance:
    mesh: int
    rgba: Sequence[float]
    model: Sequence[float]
    palette_offset: int | None = None
    foliage_v: float | None = None


@dataclass(frozen=True)
class Sprite:
    texture: int
    rect: Sequence[float]  # Normalized left, top, right, bottom.
    uv: Sequence[float]    # Normalized atlas rectangle with the same origin.
    rgba: Sequence[float]


@dataclass(frozen=True)
class Scene:
    width: int
    height: int
    view_projection: Sequence[float]
    meshes: Sequence[Mesh]
    instances: Sequence[Instance]
    textures: Sequence[Texture] = ()
    drum: DrumParameters | None = None
    bone_palette: Sequence[Sequence[float]] = ()
    grass: GrassParameters | None = None
    sprites: Sequence[Sprite] = ()
    grass_edge: GrassEdgeParameters | None = None


def float_bytes(values, count, label):
    if len(values) != count or not all(isfinite(value) for value in values):
        raise ValueError(f'invalid {label}')
    try:
        return pack(f'<{count}f', *values)
    except OverflowError as error:
        raise ValueError(f'invalid {label}') from error


def _sprite_bytes(sprites, texture_count):
    if not sprites:
        return b''
    if len(sprites) > 4096:
        raise ValueError('invalid sprite count')
    data = bytearray(pack('<I', len(sprites)))
    for sprite in sprites:
        if not isinstance(sprite.texture, int) or not 0 <= sprite.texture < texture_count:
            raise ValueError('invalid sprite texture reference')
        data.extend(pack('<I', sprite.texture))
        for rect in (sprite.rect, sprite.uv):
            encoded = float_bytes(rect, 4, 'sprite rectangle')
            left, top, right, bottom = unpack('<4f', encoded)
            if not (0 <= left < right <= 1 and 0 <= top < bottom <= 1):
                raise ValueError('invalid sprite rectangle')
            data.extend(encoded)
        color = float_bytes(sprite.rgba, 4, 'sprite color')
        if not all(0 <= value <= 1 for value in unpack('<4f', color)):
            raise ValueError('invalid sprite color')
        data.extend(color)
    return data


def _foliage_slots(mesh, textures):
    foliage = mesh.foliage
    if foliage is None:
        return (0, 0, 0)
    if mesh.grass is not None or mesh.texture is not None or mesh.joint_count or (
            (mesh.alpha_cutoff is None) != (foliage.opacity is None)):
        raise ValueError('invalid foliage mesh layout')
    slots = foliage.gray, foliage.gradient, foliage.opacity
    if any(not isinstance(slot, int) or not 0 <= slot < len(textures) for slot in slots[:2]) or (
            foliage.opacity is not None and (not isinstance(foliage.opacity, int) or not 0 <= foliage.opacity < len(textures))):
        raise ValueError('invalid foliage texture references')
    gray, gradient = (textures[slot] for slot in slots[:2])
    mask = textures[foliage.opacity] if foliage.opacity is not None else gray
    if any(texture.srgb or texture.clamp or texture.bc5_signed for texture in (gray, mask)) or not (
            gradient.srgb and gradient.clamp and gradient.repeat_v and not gradient.bc5_signed):
        raise ValueError('invalid foliage texture formats or sampler addressing')
    return tuple(slot + 1 if slot is not None else 0 for slot in slots)


def write_snapshot(path: Path, scene: Scene) -> None:
    """Replace a snapshot only after the full scene has been validated and written."""
    if not (0 < scene.width <= 8192 and 0 < scene.height <= 8192 and scene.width * scene.height <= 16 << 20):
        raise ValueError('invalid image dimensions')
    if not (0 < len(scene.meshes) <= 4096 and 0 < len(scene.instances) <= 1 << 20):
        raise ValueError('invalid scene counts')
    has_skin = any(mesh.joint_count or mesh.skin for mesh in scene.meshes)
    has_grass_meshes = any(mesh.grass is not None for mesh in scene.meshes)
    sprite_bytes = _sprite_bytes(scene.sprites, len(scene.textures))
    if any(scene.textures[sprite.texture].bc5_signed for sprite in scene.sprites):
        raise ValueError('signed BC5 is only supported for grass normals')
    alpha_blend_meshes = [i for i, mesh in enumerate(scene.meshes) if mesh.alpha_blend]
    coverage_meshes = {}
    for i, mesh in enumerate(scene.meshes):
        translucent_ocean = mesh.water == WaterSurface.OCEAN_TRANSLUCENT
        if not mesh.vertex_coverage and not mesh.front_faces_only and not translucent_ocean:
            continue
        if (not translucent_ocean and (mesh.texture is None or mesh.alpha_cutoff is None)):
            raise ValueError('vertex coverage requires a masked color material or translucent ocean')
        maximum = 1 if translucent_ocean else 4
        if (len(mesh.vertex_coverage) != len(mesh.positions) or
                any(not 0 <= value <= maximum for value in mesh.vertex_coverage)):
            raise ValueError('invalid vertex coverage mesh')
        coverage_meshes[i] = float_bytes(mesh.vertex_coverage, len(mesh.positions), 'vertex coverage')
    for i in alpha_blend_meshes:
        mesh = scene.meshes[i]
        if (mesh.texture is None or mesh.alpha_cutoff is not None or mesh.grass is not None or
                mesh.foliage is not None or mesh.water is not None):
            raise ValueError('invalid alpha-blended mesh layout')
    water_meshes = [(i, mesh.water) for i, mesh in enumerate(scene.meshes) if mesh.water is not None]
    for i, material in water_meshes:
        mesh = scene.meshes[i]
        if (not isinstance(material, WaterSurface) or mesh.texture is not None or mesh.alpha_cutoff is not None or
                mesh.grass is not None or mesh.foliage is not None or mesh.joint_count):
            raise ValueError('invalid water surface mesh layout')
    has_normals = bool(water_meshes or alpha_blend_meshes or coverage_meshes) or any(
        mesh.grass and mesh.grass.normal is not None for mesh in scene.meshes) or any(
        texture.bc5_signed for texture in scene.textures)
    has_foliage = has_normals or any(mesh.foliage is not None for mesh in scene.meshes) or any(
        texture.repeat_v for texture in scene.textures)
    has_materials = has_foliage or bool(sprite_bytes) or has_grass_meshes or any(texture.srgb or texture.clamp for texture in scene.textures)
    if has_foliage and not sprite_bytes:
        sprite_bytes = pack('<I', 0)
    has_pose_fields = has_skin or has_materials
    has_mask_fields = has_pose_fields or any(mesh.alpha_cutoff is not None for mesh in scene.meshes)
    has_table = has_mask_fields or bool(scene.textures) or scene.drum is not None
    palette_count = len(scene.bone_palette)
    if (palette_count and not has_skin) or palette_count > 65536:
        raise ValueError('invalid bone palette size')
    drum_bytes = b''
    if scene.drum is not None:
        stored_drum = float_bytes(scene.drum.drum, 4, 'Drum parameters')
        angle, _, intensity, radius = unpack('<4f', stored_drum)
        if (intensity != 0 and angle == 0) or radius <= 0:
            raise ValueError('invalid Drum radius or angle')
        drum_bytes = float_bytes(scene.drum.wave, 4, 'Drum wave') + stored_drum
    grass_bytes = b''
    if scene.grass is not None:
        if not has_grass_meshes or not 0 <= scene.grass.season <= 1:
            raise ValueError('invalid grass parameters or missing ground material')
        grass_bytes = b''.join(float_bytes(row, 4, 'grass projection or texture transform')
                               for row in (scene.grass.project_u, scene.grass.project_v, scene.grass.uv0, scene.grass.uv1))
        grass_bytes += float_bytes((scene.grass.season,), 1, 'grass season')
    edge_bytes = b''
    if scene.grass_edge is not None:
        edge = scene.grass_edge
        if (not grass_bytes or not any(mesh.grass and mesh.grass.normal is not None for mesh in scene.meshes) or
                not isinstance(edge.texture, int) or not 0 <= edge.texture < len(scene.textures) or
                not 0 <= edge.ratio <= 1):
            raise ValueError('invalid grass edge parameters or missing grass normal material')
        edge_texture = scene.textures[edge.texture]
        if not (edge_texture.srgb and edge_texture.clamp) or edge_texture.repeat_v or edge_texture.bc5_signed:
            raise ValueError('grass edge texture requires sRGB and clamp addressing')
        edge_bytes = pack('<I', edge.texture) + float_bytes(edge.eye, 3, 'grass edge eye') + pack('<f', edge.ratio)
    if len(scene.textures) > MAX_SNAPSHOT_TEXTURES:
        raise ValueError('invalid texture count')
    for texture in scene.textures:
        if not (0 < texture.width <= 8192 and 0 < texture.height <= 8192 and texture.width * texture.height <= 16 << 20):
            raise ValueError('invalid texture dimensions')
        payload_size = ((texture.width + 3) // 4 * ((texture.height + 3) // 4) * 16 if texture.bc5_signed
                        else texture.width * texture.height * 4)
        if len(texture.rgba) != payload_size or (texture.bc5_signed and texture.srgb):
            raise ValueError('invalid texture bytes')
        if texture.repeat_v and not texture.clamp:
            raise ValueError('asymmetric texture addressing requires U clamp')
    flags = pack('<I', int(scene.drum is not None) | (2 if grass_bytes else 0) |
                 (4 if edge_bytes else 0)) if has_mask_fields else b''
    size = (84 + len(flags) + len(drum_bytes) + len(grass_bytes) + len(edge_bytes) + len(sprite_bytes) +
            len(scene.instances) * (76 if has_foliage else (72 if has_pose_fields else 68)))
    mesh_header = 44 if has_normals else 40 if has_foliage else (28 if has_materials else (20 if has_pose_fields else
                                                                   (16 if has_mask_fields else (12 if has_table else 8))))
    size += sum(mesh_header + len(mesh.positions) * 12 + len(mesh.indices) * 4 + len(mesh.texcoords) * 8 + len(mesh.skin) * 8
                for mesh in scene.meshes)
    if has_table:
        size += 4 + sum((12 if has_materials else 8) + len(texture.rgba) for texture in scene.textures)
    if has_pose_fields:
        size += 4 + palette_count * 48
    if water_meshes or alpha_blend_meshes or coverage_meshes:
        size += 4 + len(water_meshes) * 8
    if alpha_blend_meshes or coverage_meshes:
        size += 4 + len(alpha_blend_meshes) * 4
    if coverage_meshes:
        size += 4 + sum(8 + len(data) for data in coverage_meshes.values())
    if size > 512 << 20:
        raise ValueError('invalid file size')

    temporary = None
    try:
        with NamedTemporaryFile(dir=path.parent, prefix=path.name + '.', delete=False) as stream:
            temporary = Path(stream.name)
            if coverage_meshes:
                version = b'NXSC'
            elif alpha_blend_meshes:
                version = b'NXSB'
            elif water_meshes:
                version = b'NXSA'
            elif has_normals:
                version = b'NXS9'
            elif has_foliage:
                version = b'NXS8'
            elif sprite_bytes:
                version = b'NXS7'
            elif has_materials:
                version = b'NXS6'
            elif has_skin:
                version = b'NXS5'
            elif has_mask_fields:
                version = b'NXS4'
            else:
                version = b'NXS3' if scene.drum is not None else (b'NXS2' if has_table else b'NXS1')
            stream.write(pack('<4s4I', version, scene.width, scene.height, len(scene.meshes), len(scene.instances)))
            stream.write(float_bytes(scene.view_projection, 16, 'view projection'))
            stream.write(flags)
            stream.write(drum_bytes)
            stream.write(grass_bytes)
            stream.write(edge_bytes)
            if has_table:
                stream.write(pack('<I', len(scene.textures)))
                for texture in scene.textures:
                    stream.write(pack('<2I', texture.width, texture.height))
                    if has_materials:
                        stream.write(pack('<I', int(texture.srgb) | (2 if texture.clamp else 0) |
                                          (4 if texture.repeat_v else 0) | (8 if texture.bc5_signed else 0)))
                    stream.write(texture.rgba)
            if has_pose_fields:
                stream.write(pack('<I', palette_count))
                for matrix in scene.bone_palette:
                    stream.write(float_bytes(matrix, 12, 'bone matrix'))
            for mesh in scene.meshes:
                vertices, indices = len(mesh.positions), len(mesh.indices)
                if not (0 < vertices <= 1 << 22 and 0 < indices <= 1 << 24 and indices % 3 == 0):
                    raise ValueError('invalid geometry counts')
                if mesh.texture is not None and (not isinstance(mesh.texture, int)
                                                 or not 0 <= mesh.texture < len(scene.textures)):
                    raise ValueError('invalid mesh texture reference')
                if mesh.texture is not None and scene.textures[mesh.texture].bc5_signed:
                    raise ValueError('signed BC5 is only supported for grass normals')
                if len(mesh.texcoords) != (vertices if mesh.texture is not None or mesh.foliage is not None else 0):
                    raise ValueError('invalid texture coordinate count')
                stream.write(pack('<2I', vertices, indices))
                if has_table:
                    stream.write(pack('<I', mesh.texture + 1 if mesh.texture is not None else 0))
                if has_mask_fields:
                    cutoff = mesh.alpha_cutoff
                    if cutoff is not None and ((mesh.texture is None and mesh.foliage is None) or not 0 <= cutoff <= 1):
                        raise ValueError('invalid alpha cutoff')
                    stream.write(pack('<f', -1 if cutoff is None else cutoff))
                if has_pose_fields:
                    if (not isinstance(mesh.joint_count, int) or not 0 <= mesh.joint_count <= 256 or
                            len(mesh.skin) != (vertices if mesh.joint_count else 0) or
                            (mesh.joint_count and mesh.texture is None)):
                        raise ValueError('invalid mesh skin layout')
                    stream.write(pack('<I', mesh.joint_count))
                if has_materials:
                    material = mesh.grass
                    if material is None:
                        stream.write(pack('<2I', 0, 0))
                    else:
                        slots = (material.mix, material.gradient)
                        if (mesh.texture is not None or mesh.joint_count or
                                any(not isinstance(slot, int) or not 0 <= slot < len(scene.textures) for slot in slots)):
                            raise ValueError('invalid grass material slots or mesh layout')
                        mix, gradient = (scene.textures[slot] for slot in slots)
                        if (mix.srgb or mix.clamp or mix.bc5_signed or not gradient.srgb or not gradient.clamp or
                                gradient.repeat_v or gradient.bc5_signed):
                            raise ValueError('invalid grass texture formats or sampler addressing')
                        stream.write(pack('<2I', material.mix + 1, material.gradient + 1))
                if has_foliage:
                    stream.write(pack('<3I', *_foliage_slots(mesh, scene.textures)))
                if has_normals:
                    normal = mesh.grass.normal if mesh.grass else None
                    if normal is not None and (not isinstance(normal, int) or not 0 <= normal < len(scene.textures) or
                                               not scene.textures[normal].bc5_signed or scene.textures[normal].clamp):
                        raise ValueError('grass normal requires a repeat-addressed signed BC5 texture')
                    stream.write(pack('<I', 0 if normal is None else normal + 1))
                for position in mesh.positions:
                    stream.write(float_bytes(position, 3, 'mesh position'))
                if any(not isinstance(index, int) or not 0 <= index < vertices for index in mesh.indices):
                    raise ValueError('invalid triangle index')
                for start in range(0, indices, 4096):
                    chunk = mesh.indices[start:start + 4096]
                    stream.write(pack(f'<{len(chunk)}I', *chunk))
                for uv in mesh.texcoords:
                    stream.write(float_bytes(uv, 2, 'texture coordinate'))
                for influence in mesh.skin:
                    joints, weights = tuple(influence.joints), tuple(influence.weights)
                    if len(joints) != 4 or any(not isinstance(joint, int) or not 0 <= joint <= 255 for joint in joints):
                        raise ValueError('invalid skin joint index bytes')
                    if len(weights) != 4 or any(not isinstance(weight, int) or not 0 <= weight <= 255 for weight in weights) or sum(weights) != 255:
                        raise ValueError('invalid skin weights')
                    if any(weight and joint >= mesh.joint_count for joint, weight in zip(joints, weights)):
                        raise ValueError('skin joint index outside mesh palette')
                    stream.write(bytes(joints + weights))
            for instance in scene.instances:
                if not isinstance(instance.mesh, int) or not 0 <= instance.mesh < len(scene.meshes):
                    raise ValueError('invalid mesh reference')
                stream.write(pack('<I', instance.mesh))
                stream.write(float_bytes(instance.rgba, 4, 'instance color'))
                stream.write(float_bytes(instance.model, 12, 'instance model'))
                joint_count = scene.meshes[instance.mesh].joint_count
                offset = instance.palette_offset
                if scene.meshes[instance.mesh].grass is not None and scene.grass is None:
                    raise ValueError('grass instance lacks its frame parameters')
                if joint_count:
                    if not isinstance(offset, int) or not 0 <= offset <= palette_count - joint_count:
                        raise ValueError('invalid instance palette offset')
                elif offset is not None:
                    raise ValueError('rigid instance cannot have a palette offset')
                if has_pose_fields:
                    stream.write(pack('<I', 0xffffffff if offset is None else offset))
                foliage_v = instance.foliage_v
                if scene.meshes[instance.mesh].foliage is not None:
                    if foliage_v is None or not -1 <= foliage_v <= 2:
                        raise ValueError('invalid foliage ordinate')
                elif foliage_v is not None:
                    raise ValueError('foliage ordinate requires a graded mesh')
                if has_foliage:
                    stream.write(pack('<f', -2 if foliage_v is None else foliage_v))
            stream.write(sprite_bytes)
            if water_meshes or alpha_blend_meshes or coverage_meshes:
                stream.write(pack('<I', len(water_meshes)))
                for index, material in water_meshes:
                    stream.write(pack('<2I', index, material))
            if alpha_blend_meshes or coverage_meshes:
                stream.write(pack('<I', len(alpha_blend_meshes)))
                for index in alpha_blend_meshes:
                    stream.write(pack('<I', index))
            if coverage_meshes:
                stream.write(pack('<I', len(coverage_meshes)))
                for index, data in coverage_meshes.items():
                    stream.write(pack('<II', index, scene.meshes[index].front_faces_only))
                    stream.write(data)
        temporary.replace(path)
    finally:
        if temporary is not None:
            temporary.unlink(missing_ok=True)
