"""Verify the two center-aligned full wave passes against their captured attachments."""
from argparse import ArgumentParser
from hashlib import sha256
import json
from pathlib import Path
from struct import pack, unpack, unpack_from

import numpy as np

from ..reference_capture.overlay import ROOT
from .wave_field import WaveField, solve_field


HEIGHT = 0xD4000000
NORMAL = HEIGHT + 4
VERTEX = '0868ddfdd7d84d1f'
STAGES = {HEIGHT: '8ca03f9518cdc39c', NORMAL: '08d77ec4d58136e4'}
SAMPLER = (1, 1, 5, 0, 0)


def _attachments(case):
    stages, samples = {}, {}
    replacements = {}
    synthetic = False
    for line in (case / 'stdout.log').read_text(encoding='utf-8', errors='replace').splitlines():
        words = line.split()
        if words[:2] == ['river-wave', 'stage']:
            _, _, tag, vertex, fragment, target, *constants = words
            tag = int(tag, 16)
            if tag in stages or vertex != VERTEX or STAGES.get(tag) != fragment or len(constants) != 8:
                raise ValueError('unexpected or duplicate wave pipeline')
            stages[tag] = int(target, 16), unpack('<8f', pack('<8I', *(int(c, 16) for c in constants)))
        elif words[:2] == ['river-wave', 'sample']:
            _, _, tag, binding, texture, *sampler = words
            key = int(tag, 16), int(binding)
            if key in samples or tuple(map(int, sampler)) != SAMPLER:
                raise ValueError('unexpected or duplicate wave sampler')
            samples[key] = int(texture, 16)
        elif words[:2] == ['river-wave', 'synthetic-input']:
            synthetic = words[2:] == ['256', '256']
        elif words[:2] == ['river-wave', 'replace']:
            _, _, phase, outcome, guards = words
            phase = int(phase)
            if phase not in (0, 1) or phase in replacements:
                raise ValueError('duplicate or invalid wave replacement phase')
            replacements[phase] = outcome, int(guards, 16)
    if set(stages) != set(STAGES) or set(samples) != {(HEIGHT, 0), (HEIGHT, 1), (NORMAL, 0)}:
        raise ValueError('wave witness is missing stages or sample bindings')
    if stages[HEIGHT][0] != samples[NORMAL, 0] or len({
            samples[HEIGHT, 0], samples[HEIGHT, 1], stages[HEIGHT][0], stages[NORMAL][0]}) != 4:
        raise ValueError('height and normal stages do not use the expected image chain')
    return stages[HEIGHT][1], stages[NORMAL][1], synthetic, replacements


def _image(case, tag, channels):
    data = (case / 'frames' / f'00000_{tag:x}.raw').read_bytes()
    expected_format = 76 if channels == 1 else 83
    if (len(data) != 12 + 256 * 256 * channels * 2 or
            unpack_from('<3I', data) != (256, 256, expected_format)):
        raise ValueError('wave attachment is not the expected level-zero R16F or RG16F image')
    image = np.frombuffer(data, dtype='<f2', offset=12).reshape(256, 256, channels)
    if not np.isfinite(image).all():
        raise ValueError('nonfinite packed half values in wave attachment')
    return image


def _counts(reference, actual):
    if reference.shape != actual.shape or not np.isfinite(actual).all():
        raise ValueError('wave result has invalid extent or values')
    deltas = np.abs(reference.astype(np.float32) - actual.astype(np.float32))
    return dict(exact_components=int(np.count_nonzero(reference.view('u2') == actual.view('u2'))),
                components=reference.size, max_absolute=float(deltas.max()),
                sha256=sha256(actual.tobytes()).hexdigest())


def verify(case, gpu_fixture=None, gpu_result=None, *, expect=None, stock_case=None):
    wave, normal, synthetic, replacements = _attachments(case)
    power = _image(case, HEIGHT + 1, 1)[:, :, 0]
    history = _image(case, HEIGHT + 2, 2)
    height = _image(case, HEIGHT + 3, 2)
    normal_input = _image(case, NORMAL + 1, 2)
    normals = _image(case, NORMAL + 3, 2)
    if height.tobytes() != normal_input.tobytes():
        raise ValueError('the normal pass did not read the exact preceding produced image')
    if synthetic and (not np.any(power) or not np.any(history) or not np.any(normals)):
        raise ValueError('synthetic wave fixture must exercise every stage')
    simulation = WaveField(wave[:2], *wave[2:5])
    cpu_height, cpu_normal = solve_field(history, power, simulation, normal[:2], normal[5], normal[6:8],
                                        address=('repeat', 'repeat'), toward_zero=True)
    result = dict(extent=[256, 256], synthetic=synthetic, height_shader=STAGES[HEIGHT],
                  normal_shader=STAGES[NORMAL], input_power_nonzero=int(np.count_nonzero(power)),
                  input_history_nonzero=int(np.count_nonzero(history)),
                  height_cpu=_counts(height, cpu_height), normal_cpu=_counts(normals, cpu_normal))
    if replacements:
        result['replacement'] = {phase: dict(outcome=outcome, guard_mask=mask)
                                 for phase, (outcome, mask) in replacements.items()}
    if expect is not None and replacements != {0: (expect, 15), 1: (expect, 15)}:
        raise ValueError(f'expected both wave stages to report {expect} under all guards, got {replacements}')
    if stock_case is not None:
        stock_wave, stock_normal, stock_synthetic, stock_replacements = _attachments(stock_case)
        if (wave != stock_wave or normal[:2] != stock_normal[:2]
                or normal[5:] != stock_normal[5:] or synthetic != stock_synthetic
                or any(outcome != 'forced-stock' for outcome, _ in stock_replacements.values())):
            raise ValueError('wave controls use different active constants, fixtures or replacement mode')
        for tag, channels in ((HEIGHT + 1, 1), (HEIGHT + 2, 2), (HEIGHT + 3, 2), (NORMAL + 1, 2), (NORMAL + 3, 2)):
            if _image(case, tag, channels).tobytes() != _image(stock_case, tag, channels).tobytes():
                raise ValueError(f'wave input or attachment differs from stock at {tag:x}')
        result['stock_attachments_exact'] = True

    if gpu_fixture is not None:
        if (*wave[:2], *normal[:2]) != (1 / 256,) * 4:
            raise ValueError('the Vulkan wave proof requires a one-texel stencil')
        header = pack('<4s8I6f', b'NWF1', 256, 256, 1, 1, 1, 1, 3, 1,
                      *wave[2:5], *normal[5:8])
        power_words = power.view('<u2').astype('<u4')
        gpu_fixture.write_bytes(header + history.tobytes() + power_words.tobytes())
    if gpu_result is not None:
        output = gpu_result.read_bytes()
        if len(output) != 2 * height.nbytes:
            raise ValueError('wrong Vulkan wave output length')
        computed = np.frombuffer(output, dtype='<f2').reshape(2, *height.shape)
        result.update(height_vulkan=_counts(height, computed[0]), normal_vulkan=_counts(normals, computed[1]))
    return result


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('case', type=Path)
    parser.add_argument('--gpu-fixture', type=Path)
    parser.add_argument('--gpu-result', type=Path)
    parser.add_argument('--expect', choices=('native', 'forced-stock'))
    parser.add_argument('--stock-case', type=Path, help='Require matching source and destination bytes against this case')
    args = parser.parse_args()
    if args.gpu_fixture is not None and not args.gpu_fixture.resolve().is_relative_to(ROOT / 'private'):
        parser.error('write copied wave inputs under private/')
    try:
        report = verify(args.case, args.gpu_fixture, args.gpu_result, expect=args.expect, stock_case=args.stock_case)
    except (OSError, ValueError) as error:
        parser.error(str(error))
    print(json.dumps(report, indent=2))


if __name__ == '__main__':
    main()
