"""Write a neutral grass lookup fixture for CPU and Vulkan comparison."""

from argparse import ArgumentParser
from hashlib import sha256
import json
from math import isfinite
from pathlib import Path
from struct import iter_unpack, pack, unpack

from ..capture import read_capture
from .assets import select_grass_parameters
from .ground import (GRADATION, MIX, PRIVATE, base_lookup, load_ground, material_srt_rows, projected_uv)


def floats(values):
    return pack(f'<{len(values)}f', *values)


def float_values(values):
    return unpack(f'<{len(values)}f', floats(values))


def make_vectors(textures, evidence, capture):
    source = select_grass_parameters(capture)
    projection = (source.project_u, source.project_v)
    srt0, srt1 = (tuple(float_values(row) for row in material_srt_rows(evidence['texture_srt'][f'tex_srt{index}']))
                  for index in range(2))
    season = source.season
    cases = (
        ('origin', (0, 0, 0), season),
        ('tile_center', (5, 3, 5), season),
        ('negative_wrap', (-47.25, 1, -19.75), season),
        ('positive_wrap', (95.75, 12, 53.125), season),
        ('repeat_boundary', (10, 0, -10), season),
        ('first_season_texel', (2, 0, 4), 0),
        ('last_season_texel', (2, 0, 4), 1),
    )
    records = []
    inputs = bytearray()
    expected = bytearray()
    for name, position, atlas_coord in cases:
        point = float_values((*position, atlas_coord))
        uv0 = float_values(projected_uv(point[:3], projection, srt0))
        uv1 = float_values(projected_uv(point[:3], projection, srt1))
        rgb = float_values(base_lookup(textures[GRADATION], textures[MIX], uv0, uv1, point[3]))
        inputs.extend(floats(point))
        expected.extend(floats((*uv0, *uv1, *rgb, 1.0)))
        records.append(dict(name=name, wave_adjusted_world=point[:3], season_v=point[3], uv0=uv0, uv1=uv1,
                            linear_rgb=rgb))
    params = (*projection[0], *projection[1], *srt0[0], *srt1[0], *srt0[1][:2], *srt1[1][:2])
    return {
        'source_frame': capture.frame,
        'season_v': season,
        'source_projection': projection,
        'srt_rows': (srt0, srt1),
        'max_uv_error': 0.000001,
        'max_linear_color_error': 0.005,
        'cases': records,
    }, {'parameters.bin': floats(params), 'points.bin': inputs, 'expected.bin': expected}


def compare_results(expected, actual, *, uv_limit, color_limit):
    if len(expected) != len(actual) or not expected or len(expected) % 32:
        raise ValueError('GPU lookup result size differs from the expected sample array')
    max_uv = max_color = 0.0
    for first, second in zip(iter_unpack('<8f', expected), iter_unpack('<8f', actual), strict=True):
        if not all(isfinite(value) for value in second):
            raise ValueError('GPU lookup result contains a non-finite sample')
        differences = [abs(a - b) for a, b in zip(first, second, strict=True)]
        max_uv = max(max_uv, *differences[:4])
        max_color = max(max_color, *differences[4:])
    if max_uv > uv_limit or max_color > color_limit:
        raise ValueError(f'lookup results diverged with max errors {max_uv:g} UV and {max_color:g} linear RGBA')
    return dict(max_uv_error=max_uv, max_linear_color_error=max_color)


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('romfs', type=Path)
    parser.add_argument('untiler', type=Path)
    parser.add_argument('source_capture', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--gpu-output', type=Path, help='Compare the compute shader sample buffer if supplied')
    args = parser.parse_args()
    output = args.output.resolve()
    if output == PRIVATE or not output.is_relative_to(PRIVATE):
        parser.error('fixture output must be a directory under private/')
    try:
        textures, evidence = load_ground(args.romfs / 'Model/FldUnit.Nin_NX_NVN.zs', args.untiler)
        manifest, buffers = make_vectors(textures, evidence, read_capture(args.source_capture))
        manifest['textures'] = {}
        for binding, (name, format_name, address) in enumerate((
                (MIX, 'VK_FORMAT_R8G8B8A8_UNORM', 'repeat'),
                (GRADATION, 'VK_FORMAT_R8G8B8A8_SRGB', 'clamp_to_edge'))):
            texture = textures[name]
            filename = f'{name}.rgba'
            buffers[filename] = texture.rgba
            manifest['textures'][name] = dict(binding=binding, path=filename, format=format_name,
                                             extent=(texture.width, texture.height), address=address,
                                             filter='linear', lod=0, sha256=sha256(texture.rgba).hexdigest())
        if args.gpu_output:
            manifest['gpu_comparison'] = compare_results(buffers['expected.bin'], args.gpu_output.read_bytes(),
                                                         uv_limit=manifest['max_uv_error'],
                                                         color_limit=manifest['max_linear_color_error'])
        output.mkdir(parents=True, exist_ok=True)
        for name, payload in buffers.items():
            (output / name).write_bytes(payload)
        (output / 'vectors.json').write_text(json.dumps(manifest, indent=2, allow_nan=False) + '\n', encoding='utf-8')
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
