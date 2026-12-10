"""Decode mGrass's authored base lookup and render a neutral base-mip preview."""
from argparse import ArgumentParser
from hashlib import sha256
import json
from math import floor, isfinite
from pathlib import Path
from struct import unpack_from
import subprocess
from tempfile import TemporaryDirectory
from zlib import crc32

from tools.maxwell.bntx import parse_bntx

from ..bfres_geometry import GeometryError, _Bfres, _resource_member
from ..snapshot import Texture
from ..tree_capture.canopy import _assignments, _dictionary_names


PRIVATE = Path(__file__).resolve().parents[3] / 'private'
MODEL = 'Base_0'
SHAPE = 'Base_0__mGrass'
GRADATION = 'mGrass_Grd'
MIX = 'mGrass_Mix'
MAPS = {GRADATION: (0x0B06, 64, 96, 1), MIX: (0x2001, 256, 256, 9)}
SWIZZLES = {GRADATION: (2, 3, 4, 1), MIX: (2, 3, 4, 5)}
LOOKUP_SAMPLERS = {'_s0': (0, 0, 2), '_grd0': (2, 2, 2)}


def november_calendar(path):
    """Report the authored calendar entries surrounding the freeze on November 22."""
    data = path.read_bytes()
    if len(data) < 28 or data[12:16] != b'VSCB':
        raise ValueError('unexpected SeasonCalendar header')
    count, stride, columns = unpack_from('<IIH', data)
    start = 28 + columns * 8
    if start + count * stride != len(data):
        raise ValueError('invalid SeasonCalendar extent')
    offsets = dict(unpack_from('<II', data, 28 + index * 8) for index in range(columns))
    fields = ('Month u8', 'Day u8', 'Season_N u8', 'Season_S u8', 'Snow_N u8', 'Snow_S u8')
    positions = [offsets.get(crc32(field.encode('ascii')), stride) for field in fields]
    if max(positions) >= stride or len(set(positions)) != len(fields):
        raise ValueError('unexpected SeasonCalendar date or season columns')
    dates = []
    for row in range(count):
        month, day, north, south, north_snow, south_snow = (data[start + row * stride + i] for i in positions)
        if month == 11:
            dates.append((day, north, south, north_snow, south_snow))
    before = max((entry for entry in dates if entry[0] <= 22), default=None)
    after = min((entry for entry in dates if entry[0] > 22), default=None)
    if before is None or after is None:
        raise ValueError('missing November 22 SeasonCalendar bracket')
    return [dict(zip(('day', 'north_season', 'south_season', 'north_snow', 'south_snow'), entry, strict=True))
            for entry in (before, after)]


def material_evidence(asset, *, model_name=MODEL, shape_name=SHAPE, expected_mesh=None):
    model = asset.model(model_name)
    shape = asset.named_record(asset.u64(model + 40), asset.u16(model + 106), 96, b'FSHP', shape_name)
    textures = asset.material_textures(model, shape, 'mGrass')
    material = asset.u64(model + 56) + 168 * asset.u16(shape + 82)
    samplers = _dictionary_names(asset, asset.u64(material + 72))
    assign = asset.u64(material + 32)
    asset.extent(assign, 64, 'mGrass shader assignment')
    shader = tuple(asset.name(asset.u64(assign + offset)) for offset in (0, 8))
    aliases = _assignments(asset, asset.u64(assign + 32), asset.u64(assign + 40))
    options = _assignments(asset, asset.u64(assign + 48), asset.u64(assign + 56))
    maps = dict(zip(samplers, textures, strict=True))
    if shader != ('Park_UBER', 'park_uber') or {name: maps.get(aliases.get(name)) for name in ('_n0', '_s0', '_ex0', '_ex1', '_ex2')} != {
        '_n0': 'mGrass_Nrm', '_s0': MIX, '_ex0': MIX, '_ex1': GRADATION, '_ex2': 'mGrass_GrdEdge',
    }:
        raise GeometryError(f'unexpected {model_name}/{shape_name} shader or sampler assignments')
    if asset.data[shape + 91] != 1:
        raise GeometryError(f'expected one draw mesh for {model_name}/{shape_name}')
    geometry = asset.decode(model_name, shape_name, 0, True)
    if expected_mesh is not None and (tuple(map(tuple, expected_mesh.positions)) != geometry.positions or
                                      tuple(expected_mesh.indices) != tuple(geometry.indices)):
        raise GeometryError(f'selected mesh differs from the authored {model_name}/{shape_name} geometry')
    offsets, values = asset.u64(material + 80), asset.u64(material + 96)
    count = asset.u16(material + 158)
    asset.extent(offsets, count * 32, 'mGrass parameter definitions')
    transforms = {}
    for index in range(count):
        parameter = offsets + index * 32
        name = asset.name(asset.u64(parameter + 8))
        if name not in ('tex_srt0', 'tex_srt1', 'tex_srt2'):
            continue
        kind, size, offset = unpack_from('<BBH', asset.data, parameter + 16)
        if (kind, size) != (0x1E, 24) or name in transforms:
            raise GeometryError(f'unexpected mGrass texture transform {name}')
        asset.extent(values + offset, size, 'mGrass texture transform')
        transforms[name] = unpack_from('<6f', asset.data, values + offset)
    if len(transforms) != 3:
        raise GeometryError('incomplete mGrass texture transforms')
    sampler_table = asset.u64(material + 64)
    asset.extent(sampler_table, len(samplers) * 32, 'mGrass sampler table')
    sampler_states = {}
    for name, wrap in LOOKUP_SAMPLERS.items():
        offset = sampler_table + 32 * samplers.index(name)
        u, v, w, compare, border, anisotropy, filters, minimum, maximum, bias = unpack_from(
            '<6BH3f', asset.data, offset)
        if (u, v, w) != wrap or (compare, border, anisotropy, filters, minimum, maximum, bias) != (
                0, 0, 4, 0x6A, 0.0, 13.0, 0.0):
            raise GeometryError(f'unexpected authored mGrass sampler state {name}')
        address = {0: 'repeat', 2: 'clamp'}
        sampler_states[name] = dict(wrap=(address[u], address[v], address[w]), wrap_bytes=wrap,
                                    filter_flags=filters, anisotropy=anisotropy, lod=(minimum, maximum, bias))
    return dict(shader=shader, samplers=maps, aliases=aliases, options=options, model_uv=geometry.texcoords,
                texture_srt=transforms, sampler_states=sampler_states)


def authored_material(archive):
    return material_evidence(_Bfres(_resource_member(archive, 'output.bfres')))


def decode_base(texture, untiler):
    from PIL import Image

    format_code, width, height, levels = MAPS[texture.name]
    if (texture.format, texture.width, texture.height, texture.levels, texture.tile_mode,
        texture.depth, texture.layers, texture.samples) != (format_code, width, height, levels, 0, 1, 1, 1):
        raise ValueError(f'unexpected authored {texture.name} layout')
    offsets = [offset - texture.mip_offsets[0] for offset in texture.mip_offsets]
    tiled = texture.tiled()
    if (offsets != sorted(set(offsets)) or offsets[-1] >= len(tiled) or len(tiled) != texture.image_size
            or texture.block_height_log2 > 5):
        raise ValueError(f'invalid authored {texture.name} mip offsets')
    blocks = ((width + texture.block_w - 1) // texture.block_w) * ((height + texture.block_h - 1) // texture.block_h)
    size = blocks * texture.bpb
    with TemporaryDirectory(dir=PRIVATE) as temporary:
        folder = Path(temporary)
        source, params = folder / 'ground.tiled.bin', folder / 'ground.txt'
        source.write_bytes(tiled)
        params.write_text(f'{width} {height} 1 {levels} {texture.block_w} {texture.block_h} '
                          f'{texture.bpb} {1 << texture.block_height_log2} {texture.format_name}\n'
                          + ' '.join(map(str, offsets)) + '\n', encoding='ascii')
        result = subprocess.run([str(untiler.resolve(strict=True)), str(source), str(params), str(folder)],
                                capture_output=True, text=True)
        if result.returncode:
            raise ValueError(f'{texture.name} untiling failed\n{result.stderr or result.stdout}')
        with (folder / 'ground.linear.bin').open('rb') as file:
            base = file.read(size)
    if len(base) != size:
        raise ValueError(f'truncated {texture.name} base mip')
    if format_code == 0x2001:
        base = Image.frombytes('RGBA', (width, height), base, 'bcn', (7, 'BC7')).tobytes()
    return Texture(width, height, base)


def load_ground(archive, untiler, *, expected_mesh=None):
    data = _resource_member(archive, 'output.bfres')
    return load_ground_asset(_Bfres(data), untiler, expected_mesh=expected_mesh)


def load_ground_asset(asset, untiler, *, expected_mesh=None):
    data = asset.data
    evidence = material_evidence(asset, expected_mesh=expected_mesh)
    bntx = data.find(b'BNTX\0\0\0\0')
    if bntx < 0:
        raise ValueError('missing FldUnit BNTX')
    table = bntx + asset.u64(bntx + 0x28)
    evidence['component_swizzles'] = {}
    evidence['tiled_texture_sha256'] = {}
    textures = {}
    for index, texture in enumerate(parse_bntx(data, bntx)):
        if texture.name not in MAPS:
            continue
        if texture.name in textures:
            raise ValueError(f'duplicate {texture.name} texture')
        info = bntx + asset.u64(table + index * 8)
        asset.extent(info + 0x58, 4, 'mGrass component swizzle')
        swizzle = tuple(data[info + 0x58:info + 0x5c])
        if swizzle != SWIZZLES[texture.name]:
            raise ValueError(f'unexpected {texture.name} component swizzle')
        textures[texture.name] = decode_base(texture, untiler)
        evidence['component_swizzles'][texture.name] = swizzle
        evidence['tiled_texture_sha256'][texture.name] = sha256(texture.tiled()).hexdigest()
    if textures.keys() != MAPS.keys():
        raise ValueError('missing authored mGrass lookup inputs')
    return textures, evidence


def srgb_to_linear(value):
    return value / 12.92 if value <= 0.04045 else ((value + 0.055) / 1.055) ** 2.4


def linear_to_srgb(value):
    return value * 12.92 if value <= 0.0031308 else 1.055 * value ** (1 / 2.4) - 0.055


_SRGB = tuple(srgb_to_linear(value / 255) for value in range(256))
_UNORM = tuple(value / 255 for value in range(256))


def sample(texture, uv, *, repeat, srgb):
    """Bilinear neutral sampling at mip zero in linear shader space."""
    def axis(coord, dimension):
        texel = coord * dimension - 0.5
        start = floor(texel)
        fraction = texel - start
        for index, weight in ((start, 1 - fraction), (start + 1, fraction)):
            yield (index % dimension if repeat else min(dimension - 1, max(0, index))), weight

    result = [0.0] * 4
    for y, vertical in axis(uv[1], texture.height):
        for x, horizontal in axis(uv[0], texture.width):
            offset = (y * texture.width + x) * 4
            for channel in range(4):
                lut = _SRGB if srgb and channel < 3 else _UNORM
                result[channel] += lut[texture.rgba[offset + channel]] * horizontal * vertical
    return tuple(result)


def base_lookup(gradation, mixture, uv0, uv1, season_v):
    """Evaluate the Base_0 gradient lookup before edge, normal, color and lighting terms."""
    if not 0 <= season_v <= 1 or not all(isfinite(value) for value in (*uv0, *uv1)):
        raise ValueError('expected finite texture coordinates and a normalized season coordinate')
    red = sample(mixture, uv1, repeat=True, srgb=False)[0]
    alpha = sample(mixture, uv0, repeat=True, srgb=False)[3]
    return sample(gradation, (red * alpha, season_v), repeat=False, srgb=True)[:3]


def material_srt_rows(encoded):
    """Pack the two rows used by the unrotated, untranslated Maya mGrass parameters."""
    mode, scale_u, scale_v, angle, translation_u, translation_v = encoded
    if (mode, angle, translation_u, translation_v) != (0, 0, 0, 0):
        raise ValueError('expected the mGrass Maya texture transform without rotation or translation')
    if not (isfinite(scale_u) and isfinite(scale_v) and scale_u > 0 and scale_v > 0):
        raise ValueError('expected finite positive mGrass texture scales')
    return ((scale_u, -0.0, 0.0, scale_v), (0.0, 1.0 - scale_v, 0.0, 0.0))


def projected_uv(position, projection, transform):
    """Apply a material transform to the position after FieldWave and before Drum."""
    u, v = (sum(value * coefficient for value, coefficient in zip(position, axis[:3], strict=True)) + axis[3]
            for axis in projection)
    linear, offset = transform
    return (linear[0] * u + linear[2] * v + offset[0],
            linear[1] * u + linear[3] * v + offset[1])


def preview(textures, row, uv1_scale):
    """Show the lookup for an explicit atlas row and a unit UV0 patch."""
    from PIL import Image

    gradation, mixture = textures[GRADATION], textures[MIX]
    season_v = (row + 0.5) / gradation.height
    size = 128
    rgb = bytearray()
    for y in range(size):
        for x in range(size):
            uv0 = ((x + 0.5) / size, (y + 0.5) / size)
            uv1 = tuple(value * scale for value, scale in zip(uv0, uv1_scale, strict=True))
            rgb.extend(round(linear_to_srgb(value) * 255) for value in base_lookup(gradation, mixture, uv0, uv1, season_v))
    return Image.frombytes('RGB', (size, size), bytes(rgb))


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('romfs', type=Path)
    parser.add_argument('untiler', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--atlas-row', type=int, help='Preview this row without assigning a calendar date')
    args = parser.parse_args()
    output = args.output.resolve()
    if not output.is_relative_to(PRIVATE) or args.atlas_row is not None and not 0 <= args.atlas_row < 96:
        parser.error('output must be under private/ and the preview row must be 0–95')
    textures, evidence = load_ground(args.romfs / 'Model/FldUnit.Nin_NX_NVN.zs', args.untiler)
    from PIL import Image

    output.mkdir(parents=True, exist_ok=True)
    evidence['maps'] = {}
    evidence['november_22_calendar_bracket'] = november_calendar(args.romfs / 'Bcsv/SeasonCalendar.bcsv')
    for name, texture in textures.items():
        Image.frombytes('RGBA', (texture.width, texture.height), texture.rgba).save(output / f'{name}.png')
        evidence['maps'][name] = dict(extent=(texture.width, texture.height), rgba_sha256=sha256(texture.rgba).hexdigest())
    if args.atlas_row is not None:
        uv1_scale = evidence['texture_srt']['tex_srt1'][1:3]
        preview(textures, args.atlas_row, uv1_scale).save(output / f'lookup-row-{args.atlas_row}.png')
        evidence['preview'] = dict(atlas_row=args.atlas_row, season_v=(args.atlas_row + 0.5) / 96,
                                   uv0='unit patch', uv1_scale=uv1_scale, uv1_phase='zero', mip=0)
    (output / 'mgrass.json').write_text(json.dumps(evidence, indent=2) + '\n', encoding='utf-8')


if __name__ == '__main__':
    main()
