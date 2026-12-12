"""Decode authored hair with its live vertex coverage mask and base color."""
from hashlib import file_digest, sha256
from math import isfinite
import re
from struct import Struct, iter_unpack, unpack, unpack_from

from tools.maxwell.bntx import find_textures

from ..albedo import decode_albedo
from ..bfres_geometry import GeometryError, _Bfres, _resource_member
from ..model_capture.skin import IDENTITY, matrix_bindings, vertex_influences
from ..snapshot import Instance, Mesh, Scene, Texture, write_snapshot
from ..terrain_material.ground import linear_to_srgb, srgb_to_linear
from ..tree_capture.canopy import _assignments, _dictionary_names, _untile_base, render_info


RGBA = Struct('<4B')
RGBA_HALF = Struct('<4e')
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


def scalp_albedo(asset, material, textures, untiler, colors):
    assign = asset.u64(material + 32)
    options = _assignments(asset, asset.u64(assign + 48), asset.u64(assign + 56))
    if options.get('material_diffuse_color') != '200' or options.get('albed_texcoord') != '0':
        raise GeometryError('unsupported scalp albedo assignment')
    if options.get('tev_tev0_calc_mode') == '7' and 'mHairSkin_AlbGry' in textures:
        return tint_hair_albedo(textures['mHairSkin_AlbGry'], untiler, colors[0])
    if (options.get('tev_tev0_calc_mode') != '12' or options.get('tev_tev0_color_c_channel') != '6' or
            'mHairSkin_Alb' not in textures):
        raise GeometryError('unsupported scalp color blend')
    base = decode_albedo(textures['mHairSkin_Alb'], untiler)
    primary, secondary = colors
    linear = tuple(srgb_to_linear(value / 255) for value in range(256))
    pixels = bytearray(base.rgba)
    for offset, (r, g, b, blend) in enumerate(iter_unpack('<4B', base.rgba)):
        ratio = blend / 255
        for channel, value in enumerate((r, g, b)):
            tint = primary[channel] * (1 - ratio) + secondary[channel] * ratio
            pixels[4 * offset + channel] = round(255 * linear_to_srgb(linear[value] * tint))
        # This alpha is the color blend weight. The evaluated vertex mask supplies cutout coverage.
        pixels[4 * offset + 3] = 255
    return Texture(base.width, base.height, bytes(pixels))


def decode(romfs, untiler, cache, name, bones, mask, color_bits, scalp_bits=''):
    if (not re.fullmatch(r'PlayerHair[A-Za-z0-9_]{1,53}', name) or not 0 < bones <= 46 or not 0 < mask <= 255 or
            (scalp_bits and len(scalp_bits) != 48) or (mask > 15 and not scalp_bits)):
        raise ValueError('invalid live hair model, skeleton or material')
    color = linear_hair_color(color_bits)
    scalp_colors = tuple(linear_hair_color(scalp_bits[i:i + 24]) for i in range(0, len(scalp_bits), 24))
    archive = romfs / 'Model' / f'{name}.Nin_NX_NVN.zs'
    key = sha256(b'ACNH resident hair v1\0' + repr((name, bones, mask, color_bits)).encode('ascii'))
    if scalp_bits:
        key.update(b'ACNH scalp material v1\0' + scalp_bits.encode('ascii'))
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
    if not shapes or any(s.material not in ('mHair', 'mHairSkin') or s.mesh_count != 1 for s in shapes):
        raise GeometryError('unsupported hair section')
    if any(s.material == 'mHairSkin' for s in shapes) != bool(scalp_colors):
        raise GeometryError('scalp material differs from its evaluated bindings')
    texture_sources = {texture.name: texture for texture in find_textures(str(archive))}
    textures, texture_slots = [], {}
    meshes = []
    bindings = ()
    vertex_region, formats = asset.gpu_sections()
    for section in shapes:
        scalp = section.material == 'mHairSkin'
        coverage_mask = (mask >> 4) if scalp else (mask & 15)
        if not coverage_mask:
            continue
        shape = asset.named_record(asset.u64(model + 40), asset.u16(model + 106), 96, b'FSHP', section.name)
        material = asset.u64(model + 56) + 168 * asset.u16(shape + 82)
        state = render_info(asset, material, ('gsys_render_state_display_face', 'gsys_render_state_mode',
                                               'gsys_alpha_test_func'))
        if (state != {'gsys_render_state_display_face': 'front', 'gsys_render_state_mode': 'mask',
                      'gsys_alpha_test_func': 'gequal'} or asset.u16(shape + 84)):
            raise GeometryError('unsupported hair coverage or root attachment state')
        if section.material not in texture_slots:
            texture_slots[section.material] = len(textures)
            texture = (scalp_albedo(asset, material, texture_sources, untiler, scalp_colors) if scalp else
                       tint_hair_albedo(texture_sources['mHair_AlbGry'], untiler, color))
            textures.append(texture)
        influences = ()
        if asset.data[shape + 90]:
            if not bindings:
                bindings = matrix_bindings(asset, skeleton)
            influences = vertex_influences(asset, shape, len(bindings))
        samples = asset.vertex_stream(asset.u64(shape + 16), vertex_region[0], formats, '_c0',
                                      'hair coverage', {0x010b: (RGBA, None), 0x0515: (RGBA_HALF, None)}, 4)
        divisor = 255 if isinstance(samples[0][0], int) else 1
        if divisor == 1 and any(not 0 <= channel <= 4 for sample in samples for channel in sample):
            raise GeometryError('invalid authored hair coverage channels')
        coverage = tuple(sum(value for index, value in enumerate(pixel) if coverage_mask & (1 << index)) / divisor
                         for pixel in samples)
        if any(value > 4 for value in coverage):
            raise GeometryError('authored hair coverage exceeds the renderer range')
        geometry = asset.decode(name, section.name, 0, with_texcoords=True)
        meshes.append(Mesh(geometry.positions, geometry.indices, geometry.texcoords, texture_slots[section.material],
                           hair_alpha_cutoff(asset, material),
                           skin=influences, joint_count=len(bindings) if influences else 0,
                           vertex_coverage=coverage, front_faces_only=True))
    if bindings and any(not mesh.joint_count for mesh in meshes):
        raise GeometryError('unsupported mix of rigid and skinned hair sections')
    joints = len(bindings)
    instances = tuple(Instance(i, (1, 1, 1, 1), IDENTITY, 0 if joints else None) for i in range(len(meshes)))
    write_snapshot(path, Scene(1, 1, (*IDENTITY, 0, 0, 0, 1), tuple(meshes), instances, tuple(textures),
                               bone_palette=(IDENTITY,) * joints))
    print(f'live hair decoded {name} coverage={mask} joints={joints}', flush=True)
    return path, bindings, -1 if joints else 0
