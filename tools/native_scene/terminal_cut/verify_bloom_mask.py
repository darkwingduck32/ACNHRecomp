"""Check captured bloom seed output, CPU agreement and preservation of the second target."""
from argparse import ArgumentParser
from hashlib import sha256
import json
from pathlib import Path
from struct import pack, unpack_from

import numpy as np

from .bloom_mask import BloomMask, mask_seed_rgba16f
from .bloom_mask_report import witness


def read_texture(case, frame, role, width, height):
    tag = 0xb100000000000000 | frame << 4 | role
    data = (case / 'frames' / f'00000_{tag:x}.raw').read_bytes()
    if len(data) != 12 + width * height * 8 or unpack_from('<3I', data) != (width, height, 97):
        raise ValueError(f'Unexpected bloom readback at frame {frame}, role {role}')
    image = np.frombuffer(data, dtype='<f2', offset=12).reshape(height, width, 4)
    return image, sha256(data).hexdigest()


def compare_half(first, second):
    def ordered(values):
        bits = values.view(np.uint16).astype(np.int32)
        return np.where(bits & 0x8000, 0x8000 - (bits & 0x7fff), 0x8000 + bits)
    if not np.isfinite(first).all() or not np.isfinite(second).all():
        raise ValueError('Bloom comparison requires finite pixels')
    ulp = np.abs(ordered(first) - ordered(second))
    return dict(equal_values=int(np.count_nonzero(ulp == 0)), within_one_ulp=int(np.count_nonzero(ulp <= 1)),
                max_ulp=int(ulp.max()), total_values=int(ulp.size))


def verify_case(case, stock_report, mode):
    sentinel = mode == 'sentinel'
    if sentinel and len(stock_report['frames']) != 3:
        raise ValueError('The sentinel witness needs exactly three alternating frames')
    result = []
    interiors = []
    for i, row in enumerate(stock_report['frames']):
        frame = row['frame']
        force = mode == 'stock' or (sentinel and i == 1)
        expected = [0, 1] if force else [1, 0]
        if row['qualify'] != '7f' or row['splice'] != expected or sentinel != row['sentinel']:
            raise ValueError(f'Bloom {mode} path did not run at frame {frame}: {row["qualify"]}, {row["splice"]}')
        source, source_hash = read_texture(case, frame, 0, 640, 360)
        output, output_hash = read_texture(case, frame, 1, 320, 180)
        _, secondary_hash = read_texture(case, frame, 2, 320, 180)
        _, before_hash = read_texture(case, frame, 3, 320, 180)
        if secondary_hash != before_hash:
            raise ValueError(f'The secondary bloom attachment changed at frame {frame}')
        parameters = BloomMask.read(pack('<8I', *(int(word, 16) for word in row['uniform_words'])))
        comparison = compare_half(mask_seed_rgba16f(source, parameters), output)
        item = dict(frame=frame, recording_frame=row['recorded_frame'], mode='stock' if force else 'native',
                    source_sha256=source_hash, output_sha256=output_hash, secondary_sha256=secondary_hash,
                    lit_pixels=int(np.count_nonzero(np.any(output[..., :3], axis=-1))), cpu=comparison)
        if sentinel:
            if not (np.all(source[64:80, 80:96] == (32., 4., 8., .25)) and
                    np.all(source[81:92, 107:120] == (2., 48., 13., .875))):
                raise ValueError(f'Unexpected bright input texels at frame {frame}')
            interior = np.concatenate((output[32:40, 40:48].reshape(-1, 4), output[41:46, 54:60].reshape(-1, 4)))
            if not np.all(interior > 0):
                raise ValueError(f'Bright input drew no bloom in the qualified region at frame {frame}')
            interiors.append(interior)
        result.append(item)
    report = dict(frames=result)
    if sentinel:
        comparison = [compare_half(interiors[i], interiors[1]) for i in (0, 2)]
        if any(row['equal_values'] != row['total_values'] for row in comparison):
            raise ValueError('Native and stock bright interiors disagree under identical source samples')
        report['same_input_interior_stock_vs_native'] = comparison
    return report


def report_case(case, mode):
    with (case / 'stdout.log').open(encoding='utf-8', errors='replace') as lines:
        return verify_case(case, witness(lines), mode)


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('case', type=Path)
    parser.add_argument('--stock', type=Path, help='Forced stock case with matching replay frames')
    parser.add_argument('--mode', choices=('native', 'stock', 'sentinel'), default='native')
    args = parser.parse_args()
    try:
        report = report_case(args.case, args.mode)
        if args.stock:
            stock = {row['frame']: row for row in report_case(args.stock, 'stock')['frames']}
            for row in report['frames']:
                frame = row['frame']
                sample = stock.get(frame)
                matched = bool(sample and sample['source_sha256'] == row['source_sha256'])
                row['stock_same_source'] = matched
                if matched:
                    if sample['output_sha256'] == row['output_sha256']:
                        row['stock_byte_identical'] = True
                    else:
                        native_output, _ = read_texture(args.case, frame, 1, 320, 180)
                        stock_output, _ = read_texture(args.stock, frame, 1, 320, 180)
                        row['stock_byte_identical'] = False
                        row['stock_difference'] = compare_half(native_output, stock_output)
        print(json.dumps(report, indent=2))
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
