"""Model the World AO separable filter and compare it with a captured attachment."""

from argparse import ArgumentParser
import json
from pathlib import Path
from struct import unpack

import numpy as np

from tools.maxwell.containers import open_blob, walk


OFFSET_BYTES = bytes.fromhex('933ab13ff0c44e40')
WEIGHT_BYTES = bytes.fromhex('dce98f3dc679683e18e7a13e')
NEAR_OFFSET, FAR_OFFSET = unpack('<2f', OFFSET_BYTES)
FAR_WEIGHT, CENTER_WEIGHT, NEAR_WEIGHT = np.frombuffer(WEIGHT_BYTES, dtype='<f4')
STAGE_HASHES = {
    'image_filter_gaussian/v021': {'vertex': 'de184a02baa035c2', 'pixel': '697445f325dae0bb'},
    'image_filter_gaussian/v023': {'vertex': 'b3a02f03c8874768', 'pixel': '39544c79f3e81789'},
}


def authored_kernel(romfs):
    path = romfs / 'System/Agl/agl_resource.Nin_NX_NVN.release.szs'
    archive = path.read_bytes()
    root = open_blob(archive, 0, len(archive), str(path))
    if root is None:
        raise ValueError('unrecognized AGL shader archive')
    recovered = {}
    for container in walk(root):
        if not container.path.endswith('/agl_common.sharcb'):
            continue
        for variation, stages in container.programs:
            if variation not in STAGE_HASHES:
                continue
            for stage in stages:
                if stage.problems or STAGE_HASHES[variation].get(stage.kind) != stage.hash:
                    raise ValueError(f'unrecognized World AO stage {stage.id}')
                offset = stage.code_off + stage.const_off
                recovered[variation, stage.kind] = bytes(stage.data[offset:offset + stage.const_size])
    required = {(variation, 'vertex'): OFFSET_BYTES for variation in STAGE_HASHES}
    required.update({(variation, 'pixel'): WEIGHT_BYTES for variation in STAGE_HASHES})
    if recovered != required:
        raise ValueError('World AO filter kernel differs from the pinned shaders')
    return recovered['image_filter_gaussian/v023', 'vertex'], recovered['image_filter_gaussian/v023', 'pixel']


def linear_clamp(values, axis, offset):
    step = int(np.floor(offset))
    fraction = np.rint((offset - step) * 256) / 256
    texel = np.arange(values.shape[axis]) + step
    last = values.shape[axis] - 1
    low = np.take(values, texel.clip(0, last), axis=axis).astype(np.float64)
    high = np.take(values, (texel + 1).clip(0, last), axis=axis).astype(np.float64)
    return (low + (high - low) * fraction).astype(np.float16).astype(np.float32)


def round_half_toward_zero(values):
    nearest = values.astype(np.float16)
    return np.where(np.abs(nearest) > np.abs(values), np.nextafter(nearest, np.float16(0)), nearest)


def filter_axis(values, axis):
    total = linear_clamp(values, axis, -NEAR_OFFSET) * NEAR_WEIGHT
    for offset, weight in ((-FAR_OFFSET, FAR_WEIGHT), (0, CENTER_WEIGHT), (NEAR_OFFSET, NEAR_WEIGHT), (FAR_OFFSET, FAR_WEIGHT)):
        # Half samples times FP32 weights fit in FP64, then the sum rounds to FP32.
        sample = linear_clamp(values, axis, offset).astype(np.float64)
        total = (sample * np.float64(weight) + total.astype(np.float64)).astype(np.float32)
    return round_half_toward_zero(total)


def blur(source):
    if source.ndim != 3 or source.shape[2] != 4 or not all(source.shape) or source.dtype != np.float16 or not np.isfinite(source).all():
        raise ValueError('World AO source must be a non-empty finite RGBA16F image')
    filtered = filter_axis(filter_axis(source[..., 0], axis=1), axis=0)
    result = source.copy()
    result[..., 1] = filtered
    result[..., 2] = filtered
    return result


def compare(actual, estimated):
    difference = np.abs(actual.astype(np.float32) - estimated.astype(np.float32))
    changed = actual.view('<u2') != estimated.view('<u2')
    return dict(changed_values_per_channel=changed.sum(axis=(0, 1)).tolist(),
                max_absolute_error_per_channel=difference.max(axis=(0, 1)).tolist(),
                p99_absolute_error=float(np.percentile(difference[:, :, 1], 99, method='higher')))


def read_witness(case, frame):
    from ..capture import read_capture

    capture = read_capture(case / 'scene.raw', frame=frame)
    metadata = [row for row in capture.rows if row.kind == 83 and row.frame == frame and row.subtype in (11, 12, 13)]
    rows = {(row.subtype, row.fields[0]): row for row in metadata}
    required = {(subtype, axis) for subtype in (11, 12) for axis in (0, 1)}
    if not required.issubset(rows) or len(rows) != len(metadata):
        raise ValueError('expected one World AO sample and vertex metadata row per axis')
    input_a, input_b = (rows[11, axis].fields[1:3] for axis in (0, 1))
    if input_a != tuple(reversed(input_b)) or not all(input_a) or input_a[0] == input_a[1]:
        raise ValueError('World AO filters did not operate on the same ping-pong pair')
    stages = {}
    outcomes = {}
    for axis in (0, 1):
        sample, geometry = rows[11, axis], rows[12, axis]
        if ((sample.fields[4:], sample.word(26), sample.word(27), sample.word(28), sample.word(30)) !=
                ((0x29, 97), 0, (7, 6)[axis], 0, 0)):
            raise ValueError('unexpected World AO format, render-target view, or write state')
        if geometry.words[80:88] != OFFSET_BYTES or geometry.words[88:100] != WEIGHT_BYTES:
            raise ValueError('captured program constants differ from the pinned AGL assets')
        vertex = rows.get((13, axis))
        view_keys = ('base_level', 'levels', 'min_layer', 'layers', 'swizzle', 'format')
        view = dict(zip(view_keys, (sample.word(i) for i in range(16, 22)), strict=True))
        stages[('horizontal', 'vertical')[axis]] = dict(
            source=f'{sample.fields[1]:x}', destination=f'{sample.fields[2]:x}',
            min_mag=[sample.word(0), sample.word(1)], wrap=[sample.word(i) for i in range(2, 5)],
            compare_mode=sample.word(5), compare_function=sample.word(6), reduction=sample.word(7),
            lod=sample.floats(8, 3), anisotropy=sample.floats(11, 1)[0],
            source_view=view, builder_swizzle=sample.words[88:92].hex(),
            pool_swizzle=f'{sample.word(23):08x}', source_levels=sample.word(24), source_layers=sample.word(25),
            color_mask=sample.word(27), destination_view_format=sample.word(29), logic=sample.word(31),
            viewport=geometry.floats(25, 6), scissor=geometry.fields[1:5], vertex_uniforms=geometry.floats(0, 20),
            vertex_input=dict(stride=vertex.fields[1], format=vertex.fields[2], offset=vertex.fields[3],
                              stream=vertex.fields[4], first_four=vertex.words[:vertex.fields[1] * 4].hex()) if vertex else None,
            index_digest=f'{vertex.fields[5]:016x}' if vertex else None,
        )
    status = ('native', 'forced stock', 'guard', 'pipeline', 'resources', 'render pass reopen', 'oracle masked clear')
    guards = ('quad', 'raster', 'program constants', 'sampler and view', 'source image', 'destination image', 'image pair')
    for row in capture.rows:
        if (row.kind, row.subtype, row.frame) != (83, 14, frame):
            continue
        axis, source, destination, outcome, oracle, _ = row.fields
        if axis not in (0, 1) or outcome >= len(status) or axis in outcomes or (source, destination) != rows[11, axis].fields[1:3]:
            raise ValueError('unexpected native World AO Gaussian outcome')
        outcomes[axis] = dict(result=status[outcome], captured_stock_oracle=bool(oracle),
                              primed_destination=bool(row.word(1)),
                              failed_guards=[name for bit, name in enumerate(guards) if not row.word(0) & (1 << bit)])
    return stages, outcomes


def main():
    from .verify_splice import load_attachment

    parser = ArgumentParser(description=__doc__)
    parser.add_argument('case', type=Path)
    parser.add_argument('--frame', type=int, default=1381)
    parser.add_argument('--intermediate', action='store_true')
    outcome = parser.add_mutually_exclusive_group()
    outcome.add_argument('--oracle', action='store_true', help='Require same-input stock/native GPU comparisons')
    outcome.add_argument('--expect-native', action='store_true')
    outcome.add_argument('--expect-fallback', action='store_true')
    args = parser.parse_args()
    authored_kernel(args.case / 'romfs')

    def attachment(stage):
        return load_attachment(args.case, args.frame, stage, 97, 8, '<u2').view('<f2')

    raw, result = attachment(0), attachment(2)
    report = dict(final=compare(result, blur(raw)), pixel_count=raw.shape[0] * raw.shape[1])
    if args.intermediate or args.oracle or args.expect_native or args.expect_fallback:
        scratch = attachment(7)
        report['samplers_and_raster'], observed = read_witness(args.case, args.frame)
        if observed:
            report['gaussian_draws'] = {('horizontal', 'vertical')[axis]: result for axis, result in observed.items()}
        estimate = scratch.copy()
        estimate[..., :3] = filter_axis(raw[..., 0], axis=1)[..., None]
        report['first_stage'] = compare(scratch, estimate)
        estimate = raw.copy()
        estimate[..., 1:3] = filter_axis(scratch[..., 0], axis=0)[..., None]
        report['second_stage_given_intermediate'] = compare(result, estimate)
        if args.oracle and len(observed) == 2 and all(result['captured_stock_oracle'] for result in observed.values()):
            stock_horizontal, stock_vertical = attachment(8), attachment(9)
            sentinel = np.float16(-32768)
            if np.any(stock_horizontal[..., :3] == sentinel) or np.any(stock_vertical[..., 1:3] == sentinel):
                raise ValueError('stock Gaussian values overlap the coverage sentinel')
            report['same_input_gpu_oracle'] = dict(horizontal=compare(stock_horizontal, scratch),
                                                   vertical=compare(stock_vertical, result))
    print(json.dumps(report, indent=2))
    if args.oracle or args.expect_native or args.expect_fallback:
        expected = 'forced stock' if args.expect_fallback else 'native'
        if len(observed) != 2 or any(result['result'] != expected for result in observed.values()):
            raise SystemExit(f'Expected two {expected} Gaussian outcomes')
    if args.oracle:
        if not all(stage['primed_destination'] for stage in observed.values()):
            raise SystemExit('Expected an independent masked sentinel draw before each native Gaussian')
        comparison = report.get('same_input_gpu_oracle')
        if not comparison or any(any(phase['changed_values_per_channel']) for phase in comparison.values()):
            raise SystemExit('World AO Gaussian GPU result differs from the same-input stock oracle')


if __name__ == '__main__':
    main()
