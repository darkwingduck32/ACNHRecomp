"""Compare the standalone Vulkan World AO output with independent CPU rasterization."""

from argparse import ArgumentParser
import json
from pathlib import Path

import numpy as np

from .inputs import EXTENT


def compare(folder):
    shape = (EXTENT, EXTENT)
    cpu_color, gpu_color = (np.fromfile(folder / name, dtype='<f2').reshape(*shape, 4)
                            for name in ('height.rgba16f', 'vulkan-height.rgba16f'))
    cpu_depth, gpu_depth = (np.fromfile(folder / name, dtype='<f4').reshape(shape)
                            for name in ('depth.d32', 'vulkan-depth.d32'))
    mask = np.fromfile(folder / 'coverage.u8', dtype='?').reshape(shape)
    if not (np.array_equal(mask, cpu_depth != 1) and np.isfinite(gpu_depth).all() and
            np.all((0 <= gpu_depth) & (gpu_depth <= 1))):
        raise ValueError('invalid World AO coverage or depth plane')
    gpu_mask = gpu_depth != 1
    shared = mask & gpu_mask
    if not shared.any():
        raise ValueError('World AO images have no shared coverage')
    changed = mask ^ gpu_mask

    padded = np.pad(mask, 1)
    edge = np.zeros(shape, dtype=np.bool_)
    for y in range(3):
        for x in range(3):
            edge |= padded[y:y + EXTENT, x:x + EXTENT] != mask

    cpu_bits, gpu_bits = (plane.view('<u4')[shared] for plane in (cpu_depth, gpu_depth))
    ulp = np.maximum(cpu_bits, gpu_bits) - np.minimum(cpu_bits, gpu_bits)
    mismatched_red = np.count_nonzero(cpu_color[..., 0].view('<u2')[shared] != gpu_color[..., 0].view('<u2')[shared])
    mismatched_other = np.count_nonzero(cpu_color[..., 1:].view('<u2') != gpu_color[..., 1:].view('<u2'))
    return dict(cpu_coverage=int(mask.sum()), vulkan_coverage=int(gpu_mask.sum()),
                differing_coverage=int(changed.sum()), outside_one_pixel_boundary=int((changed & ~edge).sum()),
                red_mismatches_on_shared_coverage=int(mismatched_red), preserved_channel_mismatches=int(mismatched_other),
                depth_ulp_p99=int(np.percentile(ulp, 99, method='higher')), depth_ulp_max=int(ulp.max()),
                depth_absolute_max=float(np.abs(cpu_depth[shared] - gpu_depth[shared]).max()))


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('folder', type=Path)
    args = parser.parse_args()
    result = compare(args.folder)
    report = json.dumps(result, indent=2) + '\n'
    (args.folder / 'vulkan-comparison.json').write_text(report, encoding='utf-8')
    print(report, end='')
    if (result['outside_one_pixel_boundary'] or result['red_mismatches_on_shared_coverage'] or
            result['preserved_channel_mismatches'] or result['depth_ulp_max'] > 8):
        raise SystemExit(1)


if __name__ == '__main__':
    main()
