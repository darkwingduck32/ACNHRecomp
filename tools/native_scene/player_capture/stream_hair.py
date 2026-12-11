"""Decode authored hair with its live vertex coverage mask and base color."""
from hashlib import file_digest, sha256
from math import isfinite
import re
from struct import Struct, unpack, unpack_from

from tools.maxwell.bntx import find_textures

from ..bfres_geometry import GeometryError, _Bfres, _resource_member
from ..model_capture.skin import IDENTITY, matrix_bindings, vertex_influences
from ..snapshot import Instance, Mesh, Scene, Texture, write_snapshot
from ..terrain_material.ground import linear_to_srgb
from ..tree_capture.canopy import _dictionary_names, _untile_base, render_info


RGBA = Struct('<4B')
ALPHA_PARAMETERS = {'material_force_alpha': 4, 'gsys_alpha_test_ref_value': 4, 'gsys_xlu_zprepass_alpha': 16}


def hair_alpha_cutoff(asset, material):
    params, dictionary, data = (asset.u64(material + offset) for offset in (0x50, 0x58, 0x60))
    names = _dictionary_names(asset, dictionary)
    asset.extent(params, len(names) * 32, 'hair parameters')
    values = {}
    for i, name in enumerate(names):
        if name not in ALPHA_PARAMETERS:
            continue
        kind, size, offset = unpack_from('<BBH', asset.data, params + i * 32 + 16)
        if size != ALPHA_PARAMETERS[name] or kind != (0x0C if size == 4 else 0x0F) or name in values:
            raise GeometryError('invalid authored hair alpha parameter')
        asset.extent(data + offset, size, 'hair alpha value')
        values[name], = unpack_from('<f', asset.data, data + offset)
    if values.keys() != ALPHA_PARAMETERS.keys() or any(not isfinite(v) or v <= 0 for v in values.values()):
        raise GeometryError('unsupported authored hair alpha parameters')
    cutoff = values['gsys_alpha_test_ref_value']
    if cutoff > 1:
        raise GeometryError('invalid authored hair alpha threshold')
    return cutoff


def linear_hair_color(color_bits):
    if not re.fullmatch(r'[0-9a-f]{24}', color_bits):
        raise ValueError('invalid live hair base color encoding')
    color = unpack('>3f', bytes.fromhex(color_bits))
    if not all(isfinite(value) and 0 <= value <= 1 for value in color):
        raise ValueError('invalid hair base color')
    return color


def tint_hair_albedo(source, untiler, color):
    if source.format != 0x1d01:
        raise GeometryError('expected a linear BC4 hair albedo')
    gray = _untile_base(source, untiler).convert('L')
    pixels = bytearray()
    colors = tuple(bytes(round(255 * linear_to_srgb(value * channel / 255)) for value in range(256))
                   for channel in color)
    for value in gray.tobytes():
        pixels.extend((colors[0][value], colors[1][value], colors[2][value], 255))
    return Texture(gray.width, gray.height, bytes(pixels))


def decode(romfs, untiler, cache, name, bones, mask, color_bits):
    if not re.fullmatch(r'PlayerHair[A-Za-z0-9_]{1,53}', name) or not 0 < bones <= 46 or not 0 < mask <= 15:
        raise ValueError('invalid live hair model, skeleton or material')
    color = linear_hair_color(color_bits)
    archive = romfs / 'Model' / f'{name}.Nin_NX_NVN.zs'
    key = sha256(b'ACNH resident hair v1\0' + repr((name, bones, mask, color_bits)).encode('ascii'))
    with archive.open('rb') as stream:
        key.update(file_digest(stream, 'sha256').digest())
    cache.mkdir(parents=True, exist_ok=True)
    path = cache / (key.hexdigest() + '.nxs')
    if path.is_file() and path.with_suffix('.pose').is_file():
        print(f'live hair disk hit {name} coverage={mask}', flush=True)
        return path, None, None

    asset = _Bfres(_resource_member(archive, 'output.bfres'))
    model = asset.model(name)
    skeleton = asset.u64(model + 24)
    if asset.u16(skeleton + 56) != bones:
        raise GeometryError('authored hair skeleton differs from its evaluated bones')
    shapes = asset.sections(name)
    if not shapes or any(s.material != 'mHair' or s.mesh_count != 1 for s in shapes):
        raise GeometryError('unsupported hair section or companion scalp material')
    source, = (texture for texture in find_textures(str(archive))
               if texture.name == 'mHair_AlbGry' and texture.format == 0x1d01)
    texture = tint_hair_albedo(source, untiler, color)
    meshes = []
    bindings = ()
    vertex_region, formats = asset.gpu_sections()
    for section in shapes:
        shape = asset.named_record(asset.u64(model + 40), asset.u16(model + 106), 96, b'FSHP', section.name)
        material = asset.u64(model + 56) + 168 * asset.u16(shape + 82)
        state = render_info(asset, material, ('gsys_render_state_display_face', 'gsys_render_state_mode',
                                               'gsys_alpha_test_func'))
        if (state != {'gsys_render_state_display_face': 'front', 'gsys_render_state_mode': 'mask',
                      'gsys_alpha_test_func': 'gequal'} or asset.u16(shape + 84)):
            raise GeometryError('unsupported hair coverage or root attachment state')
        influences = ()
        if asset.data[shape + 90]:
            if not bindings:
                bindings = matrix_bindings(asset, skeleton)
            influences = vertex_influences(asset, shape, len(bindings))
        samples = asset.vertex_stream(asset.u64(shape + 16), vertex_region[0], formats, '_c0',
                                      'hair coverage', {0x010b: (RGBA, None)}, 4)
        coverage = tuple(sum(value for index, value in enumerate(pixel) if mask & (1 << index)) / 255
                         for pixel in samples)
        geometry = asset.decode(name, section.name, 0, with_texcoords=True)
        meshes.append(Mesh(geometry.positions, geometry.indices, geometry.texcoords, 0, hair_alpha_cutoff(asset, material),
                           skin=influences, joint_count=len(bindings) if influences else 0,
                           vertex_coverage=coverage, front_faces_only=True))
    if bindings and any(not mesh.joint_count for mesh in meshes):
        raise GeometryError('unsupported mix of rigid and skinned hair sections')
    joints = len(bindings)
    instances = tuple(Instance(i, (1, 1, 1, 1), IDENTITY, 0 if joints else None) for i in range(len(meshes)))
    write_snapshot(path, Scene(1, 1, (*IDENTITY, 0, 0, 0, 1), tuple(meshes), instances, (texture,),
                               bone_palette=(IDENTITY,) * joints))
    print(f'live hair decoded {name} coverage={mask} joints={joints}', flush=True)
    return path, bindings, -1 if joints else 0
