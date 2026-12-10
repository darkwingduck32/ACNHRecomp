"""Decode authored grass edge inputs and evaluate the pre-lighting color operator."""
from argparse import ArgumentParser
from dataclasses import dataclass
from hashlib import sha256
import json
from math import floor, isfinite, sqrt
from pathlib import Path
from struct import Struct, unpack_from
import subprocess
from tempfile import TemporaryDirectory

from tools.maxwell.bntx import parse_bntx
from tools.maxwell.containers import binstr, parse_bnsh, read_file, resdic, sarc_files, u16, u64

from ..bfres_geometry import _Bfres, _resource_member
from ..snapshot import Texture
from ..tree_capture.canopy import _dictionary_names
from .ground import MODEL, PRIVATE, SHAPE, material_evidence, sample

EDGE = 'mGrass_GrdEdge'
NORMAL = 'mGrass_Nrm'
EXPONENT = 'const_float1'
NORMAL_BIAS = 'const_float2'
VERTEX_HASH = 'c0aa42f5f330ef6d'
FRAGMENT_HASH = '20bd0cfd20c2db06'
EDGE_USER0_OFFSET = 0x140
EDGE_SCENE_OFFSET = 0x39C
MAPS = {EDGE: (0x0B06, 32, 48, 6, (2, 3, 4, 5)),
        NORMAL: (0x1E02, 256, 256, 9, (2, 3, 0, 1))}


@dataclass(frozen=True)
class EdgeMaterial:
    exponent: float
    normal_bias: float


def reflection_sources(path):
    """Resolve the exact local shader variant and its named material members."""
    archive = read_file(str(path))
    accepted, = [(offset, size) for name, offset, size in sarc_files(archive, 0)
                 if name == 'Park_UBER_All.Nin_NX_NVN.bfsha']
    base, size = accepted
    if bytes(archive[base:base+8]) != b'FSHA    ' or not (0 < base < base + size <= len(archive)):
        raise ValueError('invalid Park_UBER_All FSHA member')
    data = memoryview(archive)[base:base+size]
    header = u64(data, 0x20)
    start = u64(data, header + 0x10)
    model, = (start + i*0x100 for i in range(u16(data, header + 0x40))
              if binstr(data, u64(data, start + i*0x100)) == 'park_uber')
    bnsh = parse_bnsh(data, u64(data, model+0xa8), 'park_uber', reflect=True)
    programs = dict(bnsh.programs)
    if {item.kind: item.hash for item in programs['v01024']} != {'vertex': VERTEX_HASH, 'pixel': FRAGMENT_HASH}:
        raise ValueError('mGrass stock shader hash mismatch')
    fragment, = (line for line in bnsh.info if 'v01024 pixel ' in line)
    vertex, = (line for line in bnsh.info if 'v01024 vertex ' in line)
    if not all(token in fragment for token in ('cTexNormal@1', 'cTexExpand0@5', 'cTexExpand1@6',
                                               'cTexExpand2@7', 'Mat@3', 'User0@4')) or not all(
            token in vertex for token in ('aColor@12', 'aNormal@1', 'aPosition@0')):
        raise ValueError('unexpected Base_0 fragment or vertex binding layout')
    names = resdic(data, 0, u64(data, model+0x60))
    block = u64(data, model+0x58) + names.index('gsys_material')*32
    fields = resdic(data, 0, u64(data, block+8))
    if len(fields) != u16(data, block+28):
        raise ValueError('material parameter dictionary size mismatch')
    table = u64(data, block)
    offsets = {name: u16(data, table+16*fields.index(name)+12)-1 for name in (EXPONENT, NORMAL_BIAS)}
    if offsets != {EXPONENT: 0x124, NORMAL_BIAS: 0x128}:
        raise ValueError('unexpected material parameter offsets for Base_0')
    return dict(vertex_program=VERTEX_HASH, fragment_program=FRAGMENT_HASH, material_offsets=offsets,
                fragment_material_slot=3, fragment_user0_slot=4, edge_uniform_offset=EDGE_USER0_OFFSET,
                edge_scene_offset=EDGE_SCENE_OFFSET)


def _edge_fields(asset):
    model = asset.model(MODEL)
    shape = asset.named_record(asset.u64(model+40), asset.u16(model+106), 96, b'FSHP', SHAPE)
    material = asset.u64(model+56) + 168*asset.u16(shape+82)
    definitions, values = asset.u64(material+80), asset.u64(material+96)
    constants = {}
    for i in range(asset.u16(material + 158)):
        offset = definitions + 32*i
        name = asset.name(asset.u64(offset+8))
        if name not in (EXPONENT, NORMAL_BIAS):
            continue
        kind, size, index = unpack_from('<BBH', asset.data, offset+16)
        if (kind, size) != (12, 4) or name in constants:
            raise ValueError('unexpected mGrass edge material constant format')
        constants[name] = unpack_from('<f', asset.data, values+index)[0]
    if constants.keys() != {EXPONENT, NORMAL_BIAS} or not all(map(isfinite, constants.values())):
        raise ValueError('incomplete or nonfinite mGrass edge material constants')
    samplers = _dictionary_names(asset, asset.u64(material+72))
    samplers_verified = {}
    for name, expected in (('_n0', (0, 0, 2)), ('_gardedge0', (2, 2, 2))):
        offset = asset.u64(material+64) + 32*samplers.index(name)
        state = unpack_from('<6BH3f', asset.data, offset)
        if state != (*expected, 0, 0, 4, 0x6a, 0.0, 13.0, 0.0):
            raise ValueError(f'unexpected authored mGrass sampler state {name}')
        samplers_verified[name] = state
    vertex = asset.u64(shape+16)
    table = asset.u64(vertex+8)
    streams = tuple(asset.name(asset.u64(table+i*16)) for i in range(asset.data[vertex+76]))
    index_region, vertex_region = asset.gpu_sections()
    packed_normals = asset.vertex_stream(vertex, index_region[0], vertex_region,
                                        '_n0', 'normal', {0x020E: (Struct('<I'), None)}, 1)
    geometry_normal = tuple(tuple(max(-1.0, ((((word >> shift) & 1023) ^ 512) - 512) / 511)
                                  for shift in (0, 10, 20)) for (word,) in packed_normals)
    tangents = asset.vertex_stream(vertex, index_region[0], vertex_region,
                                   '_t0', 'tangent', {0x020B: (Struct('<4b'), 127)}, 4)
    if (len(streams) != 4 or set(streams) != {'_p0', '_n0', '_t0', '_u0'} or
            geometry_normal != ((0, 1, 0),) * 4 or tangents != ((1, 0, 0, 1),) * 4):
        raise ValueError('Base_0 vertex basis differs from the Vulkan edge material')
    return EdgeMaterial(constants[EXPONENT], constants[NORMAL_BIAS]), samplers_verified, streams, geometry_normal


def _untile(texture, untiler):
    offsets = [offset - texture.mip_offsets[0] for offset in texture.mip_offsets]
    tiled = texture.tiled()
    if (texture.tile_mode != 0 or texture.depth != 1 or texture.layers != 1 or texture.samples != 1 or
            offsets != sorted(set(offsets)) or offsets[-1] >= len(tiled) or len(tiled) != texture.image_size):
        raise ValueError(f'invalid tiled edge input {texture.name}')
    with TemporaryDirectory(dir=PRIVATE) as temporary:
        folder = Path(temporary)
        source, parameters = folder/'edge.tiled.bin', folder/'edge.txt'
        source.write_bytes(tiled)
        parameters.write_text(f'{texture.width} {texture.height} 1 {texture.levels} {texture.block_w} '
                              f'{texture.block_h} {texture.bpb} {1 << texture.block_height_log2} {texture.format_name}\n'
                              + ' '.join(map(str, offsets)) + '\n', encoding='ascii')
        subprocess.run([str(untiler.resolve(strict=True)), str(source), str(parameters), str(folder)],
                       capture_output=True, check=True)
        linear = (folder/'edge.linear.bin').read_bytes()
    count = ((texture.width + texture.block_w-1)//texture.block_w *
             ((texture.height + texture.block_h-1)//texture.block_h) * texture.bpb)
    if len(linear) < count:
        raise ValueError(f'truncated decoded {texture.name}')
    return linear[:count]


def load_edge_inputs(romfs, untiler, *, expected_mesh=None):
    reflections = reflection_sources(romfs/'Shader/Park_UBER_All.Nin_NX_NVN.szs')
    asset = _Bfres(_resource_member(romfs/'Model/FldUnit.Nin_NX_NVN.zs', 'output.bfres'))
    authoring = material_evidence(asset, expected_mesh=expected_mesh)
    material, samplers, streams, normals = _edge_fields(asset)
    bntx = asset.data.find(b'BNTX\0\0\0\0')
    if bntx < 0:
        raise ValueError('missing FldUnit BNTX')
    table = bntx + asset.u64(bntx+0x28)
    out = {}
    for index, texture in enumerate(parse_bntx(asset.data, bntx)):
        if texture.name not in MAPS:
            continue
        info = bntx + asset.u64(table + index*8)
        observed = (texture.format, texture.width, texture.height, texture.levels,
                    tuple(asset.data[info+0x58:info+0x5c]))
        if texture.name in out or observed != MAPS[texture.name]:
            raise ValueError(f'unexpected format or swizzle for {texture.name}')
        out[texture.name] = _untile(texture, untiler)
    if out.keys() != MAPS.keys():
        raise ValueError('missing authored edge or normal texture')
    return (Texture(32, 48, out[EDGE], srgb=True, clamp=True), out[NORMAL], material,
            dict(**reflections, texture_sha256={key: sha256(value).hexdigest() for key, value in out.items()},
                 sampler_states=samplers, aliases=authoring['aliases'], vertex_streams=streams,
                 geometry_normals=normals, material_values={EXPONENT: material.exponent, NORMAL_BIAS: material.normal_bias}))


def _bc4_signed(data, lane):
    first, second = unpack_from('<2b', data)
    # Signed RGTC endpoints map both -128 and -127 to -1.
    high, low = (max(-127, v)/127 for v in (first, second))
    if max(-127, first) > max(-127, second):
        codes = (high, low, *((high*(7-i) + low*i)/7 for i in range(1, 7)))
    else:
        codes = (high, low, *((high*(5-i) + low*i)/5 for i in range(1, 5)), -1.0, 1.0)
    return codes[(int.from_bytes(data[2:8], 'little') >> (3*lane)) & 7]


def sample_normal(data, uv):
    """Evaluate the authored 256-square normal texture at mip zero."""
    if len(data) != 64*64*16 or len(uv) != 2 or not all(map(isfinite, uv)):
        raise ValueError('expected BC5 SNORM base mip and finite UV')
    px, py = (value*256 - 0.5 for value in uv)
    x0, y0 = floor(px), floor(py)
    dx, dy = px-x0, py-y0
    result = [0.0, 0.0]
    for x, wx in ((x0%256, 1-dx), ((x0+1)%256, dx)):
        for y, wy in ((y0%256, 1-dy), ((y0+1)%256, dy)):
            start = ((y//4)*64 + x//4)*16
            lane = (y%4)*4 + x%4
            for channel in range(2):
                offset = start + channel*8
                result[channel] += wx*wy*_bc4_signed(data[offset:offset+8], lane)
    return tuple(result)


def edge_stage(base_rgb, endpoints, normal_x, edge_mask, n_dot_view, edge_ratio, vertex_rgb, material):
    """Return stock pre-lighting RGB and the separate scalar used by downstream lighting.

    View cosine and edge ratio are explicit evidence inputs. This operator never
    substitutes a guessed scene or view value.
    """
    edge_lo, edge_hi = endpoints
    if any(len(vector) != 3 for vector in (base_rgb, edge_lo, edge_hi, vertex_rgb)):
        raise ValueError('expected RGB vectors')
    if not all(map(isfinite, (*base_rgb, *edge_lo, *edge_hi, normal_x, edge_mask,
                              n_dot_view, edge_ratio, *vertex_rgb, material.exponent, material.normal_bias))):
        raise ValueError('nonfinite edge stage input')
    if not (-1 <= normal_x <= 1 and 0 <= edge_mask <= 1 and 0 <= n_dot_view <= 1 and material.exponent > 0):
        raise ValueError('out-of-range normalized edge stage input')
    clamp = lambda value: max(0.0, min(1.0, value))
    atten = (1 - n_dot_view)**material.exponent
    weight = edge_mask * atten
    contribution = tuple(a + (b-a)*edge_ratio for a, b in zip(edge_lo, edge_hi, strict=True))
    rgb = tuple(clamp(clamp(value + normal_x*material.normal_bias) + edge*weight + vertex)
                for value, edge, vertex in zip(base_rgb, contribution, vertex_rgb, strict=True))
    mask_cubed = edge_mask**3
    return rgb, mask_cubed + contribution[0]*atten*(edge_mask-mask_cubed)


def sample_edge_endpoints(edge, season):
    if not 0 <= season <= 1:
        raise ValueError('expected normalized grass season')
    return tuple(sample(edge, (u, season), repeat=False, srgb=True)[:3] for u in (0, 1))


def normal_view_cosine(normal_xy, tangent, bitangent, normal, to_eye):
    """Evaluate the fragment shader's tangent-basis normal/view cosine."""
    def unit(vector):
        if len(vector) != 3 or not all(map(isfinite, vector)):
            raise ValueError('expected finite float3 basis and view vectors')
        length = sqrt(sum(value * value for value in vector))
        if not length:
            raise ValueError('zero-length normal basis or view vector')
        return tuple(value / length for value in vector)

    nx, ny = normal_xy
    if not (-1 <= nx <= 1 and -1 <= ny <= 1):
        raise ValueError('expected a signed normalized normal sample')
    nz = sqrt(max(0.0, 1.0 - nx*nx - ny*ny))
    perturbed = unit(tuple(nx*t + ny*b + nz*n for t, b, n in
                            zip(unit(tangent), unit(bitangent), unit(normal), strict=True)))
    return max(0.0, min(1.0, sum(a*b for a, b in zip(perturbed, unit(to_eye), strict=True))))


def edge_ratio_for_timer(timer, sunrise_start, sunrise_end, sunset_start, sunset_end):
    """Evaluate the ordered finite mTimer transition from main+0x153dfe0."""
    if not all(map(isfinite, (timer, sunrise_start, sunrise_end, sunset_start, sunset_end))) or not (
            sunrise_start < sunrise_end <= sunset_start < sunset_end):
        raise ValueError('expected an ordered environment transition')
    if timer <= sunrise_start or timer >= sunset_end:
        return 1.0
    if timer < sunrise_end:
        return 1.0 - (timer-sunrise_start)/(sunrise_end-sunrise_start)
    if timer <= sunset_start:
        return 0.0
    return (timer-sunset_start)/(sunset_end-sunset_start)


def select_edge_ratio(capture):
    """Check that author, typed scene, and actual pack source report the same bits."""
    expected = {0: 0x153E23C, 1: 0x152E9B4, 2: 0x39052E0}
    sources = {}
    for row in capture.rows:
        if row.frame != capture.frame or row.kind != 111:
            continue
        owner, site, witness, destination, _, _ = row.fields
        if (row.subtype not in expected or site != expected[row.subtype] or not owner or
                row.subtype in sources or not 0 <= row.floats(0, 1)[0] <= 1):
            raise ValueError('invalid or ambiguous grass edge witness')
        if row.subtype == 1 and (not witness or destination != witness + EDGE_USER0_OFFSET):
            raise ValueError('edge ratio copy does not target User0 +0x140')
        sources[row.subtype] = owner, row.word(0), row.floats(0, 1)[0]
    if sources.keys() != expected.keys():
        raise ValueError('grass edge ratio needs the author, packing, and pass witnesses')
    if len(set(sources.values())) != 1:
        raise ValueError('grass edge ratio changed across scene publishing')
    return sources[0][2]


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('romfs', type=Path)
    parser.add_argument('untiler', type=Path)
    parser.add_argument('--capture', type=Path, help='Optional same-frame typed edge author, pack and pass witness')
    args = parser.parse_args()
    edge, normal, material, evidence = load_edge_inputs(args.romfs, args.untiler)
    evidence['normal_xy_at_texel_origin_center'] = sample_normal(normal, (0.5/256, 0.5/256))
    if args.capture is not None:
        from ..capture import read_capture

        evidence['typed_edge_ratio'] = select_edge_ratio(read_capture(args.capture))
    print(json.dumps(evidence, indent=2, allow_nan=False))


if __name__ == '__main__':
    main()
