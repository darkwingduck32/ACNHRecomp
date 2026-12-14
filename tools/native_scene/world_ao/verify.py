"""Match the Base_0 World AO witness to owned geometry and game-authored inputs."""

from argparse import ArgumentParser
from collections import Counter
from hashlib import sha256
import json
from pathlib import Path
from struct import pack

from ..capture import read_capture
from .inputs import (ARCHIVE, MODEL, EXTENT, WORLD_AO_CONFIG, ao_enrollments, base_geometry,
                     base_instances, source_parameters)
from .reference import render


def fnv_index(indices):
    value = 14695981039346656037
    for byte in pack('<6H', *indices):
        value = (value ^ byte) * 1099511628211 & ((1 << 64) - 1)
    return value


def verify(capture, identities, romfs, frame):
    parameters, camera, author = source_parameters(capture, romfs, frame)
    enrollments = ao_enrollments(capture, identities, frame)
    models = base_instances(enrollments)
    model_words = Counter(pack('<12f', *model) for model in models)
    positions, indices = base_geometry(romfs)
    digest = fnv_index(indices)
    replay = frame + 1
    stock = [row for row in capture.rows if row.kind == 83 and row.subtype in (2, 4) and row.frame == replay and
             row.fields[3] == digest and row.words[:48] in model_words]
    if Counter(row.words[:48] for row in stock) != model_words:
        raise ValueError(f'Base_0 World AO model transforms did not match all {len(models)} game-owned placements')
    if len({row.fields[:3] for row in stock}) != 1:
        raise ValueError('Base_0 writes more than one raw AO attachment or index range')
    color, depth, _ = stock[0].fields[:3]
    sampled_cameras = {row.words[:112] for row in capture.rows if (row.kind, row.subtype, row.frame) == (83, 3, replay)
                       and row.fields[:2] == (color, depth)}
    if sampled_cameras != {camera.words[:112]}:
        raise ValueError('stock World AO view/projection differs from the guest source')

    state = {tuple(row.word(index) for index in range(20, 28)) + row.floats(28, 4) for row in stock}
    if len(state) != 1 or any(row.subtype != 2 for row in stock):
        raise ValueError(f'World AO raster state, scissor, or target changed {state}')
    (color_format, depth_format, compare, flags, mask, cull, front, mode, left, top, width, height), = state
    if (color_format, depth_format, compare, flags, mask, cull, front, mode, left, top, width, height) != (
            0x29, 0x34, 4, 3, 1, 2, 1, 2, 0.0, float(EXTENT), float(EXTENT), -float(EXTENT)):
        raise ValueError(f'unsupported Base_0 World AO raster state {state}')

    sampled_parameters = {row.words[48:80] for row in stock}
    if len(sampled_parameters) != 1:
        raise ValueError('Base_0 World AO shader parameters vary between instances')
    if stock[0].words[48:76] != author.words[:16] + author.words[24:28] + author.words[16:24]:
        raise ValueError('World AO Wave or linear Drum parameters differ from the game-owned tuple')

    height_datum = stock[0].floats(19, 1)[0]
    if stock[0].words[76:80] != pack('<f', parameters.height_datum):
        raise ValueError('World AO fragment height datum differs from the outdoor configuration')
    details = dict(source_frame=frame, replay_frame=replay, candidate=f'{ARCHIVE}/{MODEL}',
                   base_placements=len(models), field_selector_calls=sum(row[2] for row in enrollments.values()),
                   field_selector_nodes=len(enrollments), verified_model_matrices=len(stock),
                   base_index_fnv64=f'{digest:016x}', color_texture=f'{color:x}', depth_texture=f'{depth:x}',
                   shape_camera_matches=True, field_wave=parameters.wave,
                   drum_shift=(parameters.drum_offset, parameters.drum_weight),
                   stock_fragment_height_datum=height_datum, height_datum_asset=WORLD_AO_CONFIG,
                   authored_view=parameters.view,
                   authored_projection=parameters.projection, raster=dict(nvn_format=(color_format, depth_format),
                       compare=compare, depth_test_write_blend_stencil=flags, color_mask=mask,
                       cull=cull, front=front, polygon=mode, viewport=(left, top, width, height)))
    return details, parameters, positions, indices, models


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path)
    parser.add_argument('romfs', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--frame', type=int)
    args = parser.parse_args()
    capture = read_capture(args.capture, frame=args.frame)
    identities = json.loads(args.capture.with_suffix('.raw.identity.json').read_text(encoding='utf-8-sig'))
    details, parameters, positions, indices, models = verify(capture, identities, args.romfs, capture.frame)
    color, depth, coverage = render(parameters, positions, indices, models, EXTENT, EXTENT,
                                    red_only=True, cull_back=True)
    args.output.mkdir(parents=True, exist_ok=True)
    payloads = {'height.rgba16f': color.tobytes(), 'depth.d32': depth.tobytes(),
                'coverage.u8': coverage.tobytes(), 'parameters.ubo': parameters.uniform_bytes(),
                'model.f32': b''.join(pack('<12f', *model) for model in models),
                'positions.f32': b''.join(pack('<3f', *point) for point in positions), 'indices.u16': pack('<6H', *indices)}
    for name, payload in payloads.items():
        (args.output / name).write_bytes(payload)
    details.update(candidate_covered_pixels=int(coverage.sum()),
                   sha256={name: sha256(payload).hexdigest() for name, payload in payloads.items()})
    (args.output / 'report.json').write_text(json.dumps(details, indent=2) + '\n', encoding='utf-8')


if __name__ == '__main__':
    main()
