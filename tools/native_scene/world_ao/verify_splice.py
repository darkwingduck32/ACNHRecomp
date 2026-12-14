"""Compare the stock and substituted World AO attachments and presented frames."""

from argparse import ArgumentParser
from hashlib import sha256
import json
from pathlib import Path
import re
from struct import pack, unpack_from

import numpy as np
from PIL import Image

from ..capture import read_capture
from .inputs import ARCHIVE, EXTENT, MODEL, ao_enrollments, base_geometry, base_instances, source_parameters
from .reference import render
from .verify import verify


SNAPSHOT_PREFIX = 0xa038600000000000
SPLICE = re.compile(r'native-world-ao: frame (\d+) candidates (\d+) matched (\d+) issued (\d+) remaining (\d+)')


def load_attachment(case, frame, stage, vk_format, bytes_per_pixel, dtype):
    tag = SNAPSHOT_PREFIX + (frame << 4) + stage
    path = case / 'frames' / f'00000_{tag:x}.raw'
    data = path.read_bytes()
    if unpack_from('<3I', data) != (EXTENT, EXTENT, vk_format) or len(data) != 12 + EXTENT**2 * bytes_per_pixel:
        raise ValueError(f'invalid AO attachment {path}')
    return np.frombuffer(data, dtype=dtype, offset=12).reshape((EXTENT, EXTENT, -1))


def audit_recording(scene, enrollments, source_frame, substituted):
    direct = [row for row in scene.rows if (row.kind, row.subtype, row.frame) == (83, 7, source_frame)]
    selected = [node for node, (identity, _, _) in enrollments.items() if identity == (ARCHIVE, MODEL)]
    if [row.fields[1:3] for row in direct] != selected:
        raise ValueError('direct AO recording differs from the complete typed selector order')
    count = len(selected)
    closed = [row for row in scene.rows if (row.kind, row.subtype, row.frame) == (83, 8, source_frame)]
    if len(closed) != 1 or not count or [row.word(0) for row in direct] != list(range(1, count + 1)):
        raise ValueError('expected all Base_0 pairs in one adjacent marker')
    parent, ordinal, child, incarnation, members, logical = closed[0].fields
    physical = closed[0].word(0)
    if not (parent and child and incarnation and members == count and logical - physical == 2 * count - 1 and
            all(row.fields[3] and row.fields[4:] == (child, ordinal) for row in direct)):
        raise ValueError('the sealed AO list did not preserve logical command accounting or child identity')
    expanded = [row for row in scene.rows if (row.kind, row.subtype, row.frame) == (83, 10, source_frame + 1)]
    expected = (parent, child, count, 1 if substituted else count, direct[0].fields[3], direct[-1].fields[3])
    if len(expanded) != 1 or expanded[0].fields != expected or expanded[0].word(0) != int(substituted):
        raise ValueError('AO expansion did not preserve the saved command order')
    return dict(parent=f'{parent:x}', child=f'{child:x}', child_incarnation=incarnation, marker_ordinal=ordinal,
                child_calls_bypassed_in_recording=count, model_binds_bypassed_in_recording=count,
                physical_span_commands=1, original_span_commands=2 * count, fallback_bind_and_call_pairs=0 if substituted else count,
                parent_logical_commands=logical, parent_physical_commands=physical)


def audit_case(case, source_frame, substituted, batched=False, recorded=False):
    raw = case / 'scene.raw'
    identities = json.loads(raw.with_suffix('.raw.identity.json').read_text(encoding='utf-8-sig'))
    scene = read_capture(raw, frame=source_frame)
    replay = source_frame + 1
    enrollments = ao_enrollments(scene, identities, source_frame) if batched or recorded else {}
    if batched:
        parameters, _, _ = source_parameters(scene, case / 'romfs', source_frame)
        positions, indices = base_geometry(case / 'romfs')
        models = base_instances(enrollments)
        subtype = 9 if recorded else 6
        verified = [row for row in scene.rows if (row.kind, row.subtype, row.frame) == (83, subtype, replay)]
        if len(verified) != 1:
            raise ValueError('expected one committed native AO span')
        parent, epoch, first, last, child, placements = verified[0].fields
        if not (parent and epoch and child and placements == len(models) and
                last - first + 1 == (1 if recorded else 2 * placements)):
            raise ValueError('the committed AO span differs from the complete typed source')
        summary = dict(source_frame=source_frame, replay_frame=replay, base_placements=placements,
                       verified_model_matrices=placements, recorded_span=dict(parent=f'{parent:x}', epoch=epoch,
                           first=first, last=last, child=f'{child:x}'))
    else:
        details, parameters, positions, indices, models = verify(scene, identities, case / 'romfs', source_frame)
        summary = {key: details[key] for key in ('source_frame', 'replay_frame', 'base_placements', 'verified_model_matrices')}
    if recorded:
        summary['recording'] = audit_recording(scene, enrollments, source_frame, substituted)

    entries = [tuple(map(int, match)) for match in SPLICE.findall((case / 'stdout.log').read_text(encoding='utf-8', errors='replace'))]
    issued = 1 if batched else (len(models) if substituted else 0)
    expected = (len(models), issued, 0)
    min_candidates = 1 if batched else len(models)
    if len(entries) != 1 or entries[0][0] != replay or entries[0][1] < min_candidates or entries[0][2:] != expected:
        raise ValueError(f'{case}: expected AO replay frame {replay}, (matched, issued, remaining) {expected}, got {entries}')
    names = ('raw_rgba16f', 'depth_d32', 'blurred_rgba16f', 'base_rgba16f', 'base_depth_d32',
             'before_base_rgba16f', 'before_base_depth_d32')
    rgba16f, d32 = (97, 8, '<u2'), (126, 4, '<u4')
    formats = (rgba16f, d32, rgba16f, rgba16f, d32, rgba16f, d32)
    images = {name: load_attachment(case, replay, stage, *form)
              for stage, (name, form) in enumerate(zip(names, formats, strict=True))
              if stage < 3 or (case / 'frames' / f'00000_{SNAPSHOT_PREFIX + (replay << 4) + stage:x}.raw').is_file()}
    with Image.open(case / 'reference.png') as present:
        images['present_rgb8'] = np.array(present.convert('RGB'))
    placements = [pack('<12f', *model) for model in models]
    summary.update(issued_native_draws=entries[0][3], index_signature_candidates=entries[0][1],
                   authored_sha256=dict(parameters=sha256(parameters.uniform_bytes()).hexdigest(),
                                        placements=sha256(b''.join(sorted(placements))).hexdigest()),
                   selector_order_sha256=sha256(b''.join(placements)).hexdigest(),
                   sha256={name: sha256(image.tobytes()).hexdigest() for name, image in images.items()})
    return summary, images, (parameters, positions, indices, models)


def compare_images(stock, other):
    if stock.keys() != other.keys() or any(image.shape != other[name].shape for name, image in stock.items()):
        raise ValueError('the stock and comparison target extents differ')
    metrics = {}
    for name, image in stock.items():
        candidate = other[name]
        changed = (image != candidate).any(axis=2)
        if name.endswith('rgba16f'):
            difference = np.abs(image.view('<f2').astype(np.float32) - candidate.view('<f2').astype(np.float32))
        elif name.endswith('depth_d32'):
            difference = np.abs(image.view('<f4') - candidate.view('<f4'))
        else:
            difference = np.abs(image.astype(np.int16) - candidate.astype(np.int16))
        data = dict(changed_pixels=int(changed.sum()), max_absolute=float(np.nanmax(difference)))
        if name.endswith('depth_d32'):
            data['max_ulp'] = int(np.abs(image.astype(np.int64) - candidate.astype(np.int64)).max())
        else:
            data['changes_per_channel'] = (image != candidate).sum(axis=(0, 1)).tolist()
        metrics[name] = data
    return metrics


def localize_base(stock, other, ground):
    target = 'base_rgba16f' if 'base_rgba16f' in stock else 'raw_rgba16f'
    depth = 'base_depth_d32' if target == 'base_rgba16f' else 'depth_d32'
    height_map, reference_depth, covered = render(*ground, EXTENT, EXTENT, red_only=True, cull_back=True)
    reference_height = height_map[:, :, 0]
    left_height, right_height = (run[target][:, :, 0].view('<f2') for run in (stock, other))
    left_depth, right_depth = (run[depth][:, :, 0].view('<f4') for run in (stock, other))
    shared_ground = covered & (left_height == reference_height) & (right_height == reference_height)
    changed = (left_height != right_height) | (left_depth != right_depth)
    depth_delta = 1e-6
    left_nearer = left_depth < reference_depth - depth_delta
    right_nearer = right_depth < reference_depth - depth_delta
    return dict(stage=target, reference_covered_pixels=int(covered.sum()), shared_base_height_pixels=int(shared_ground.sum()),
                shared_base_depth_differences=int((shared_ground & (left_depth != right_depth)).sum()),
                diff_outside_base_coverage=int((changed & ~covered).sum()),
                diff_with_nearer_depth_in_both=int((changed & covered & left_nearer & right_nearer).sum()),
                diff_with_nearer_depth_in_one=int((changed & covered & (left_nearer ^ right_nearer)).sum()),
                diff_with_nearer_depth_in_neither=int((changed & covered & ~left_nearer & ~right_nearer).sum()),
                nearer_depth_threshold=depth_delta)


def check_base_transition(images, ground):
    rgba, depth, covered = render(*ground, EXTENT, EXTENT, red_only=True, cull_back=True)
    previous, current = images['before_base_rgba16f'], images['base_rgba16f']
    depth_before_bits = images['before_base_depth_d32'][..., 0]
    depth_after_bits = images['base_depth_d32'][..., 0]
    depth_before = depth_before_bits.view('<f4')
    if not np.isfinite(depth_before).all() or not np.isfinite(depth_after_bits.view('<f4')).all():
        raise ValueError('nonfinite World AO D32 depth')
    padded = np.pad(covered, 1)
    edge = np.zeros_like(covered)
    for y in range(3):
        for x in range(3):
            edge |= padded[y:y + EXTENT, x:x + EXTENT] != covered
    # Exclude close depth ties and one-pixel differences in the CPU raster edge rule.
    must_write = covered & ~edge & (depth < depth_before - 1e-6)
    must_preserve = ~edge & (~covered | (depth_before < depth - 1e-6))
    if not must_write.any() or not must_preserve.any():
        raise ValueError('world AO transition needs both depth winners and retained pixels')

    red_expected = rgba[..., 0].view('<u2')
    red_actual = current[..., 0]
    depth_error = np.abs(depth.view('<u4')[must_write].astype(np.int64) -
                         depth_after_bits[must_write].astype(np.int64))
    return dict(winning_pixels=int(must_write.sum()), retained_pixels=int(must_preserve.sum()),
                winning_red_mismatch=int(((red_expected != red_actual) & must_write).sum()),
                retained_red_mismatch=int(((previous[..., 0] != red_actual) & must_preserve).sum()),
                retained_depth_mismatch=int(((depth_before_bits != depth_after_bits) & must_preserve).sum()),
                other_channel_mismatch=int((previous[..., 1:] != current[..., 1:]).sum()),
                winning_depth_ulp_max=int(depth_error.max()))


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('stock', type=Path)
    parser.add_argument('native', type=Path)
    parser.add_argument('--fallback', type=Path)
    parser.add_argument('--repeat-stock', type=Path)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--batch', action='store_true', help='Require one committed instanced draw in the native case')
    mode.add_argument('--recorded', action='store_true', help='Require direct recording and one committed instanced draw')
    parser.add_argument('--frame', type=int, default=1380)
    args = parser.parse_args()
    batched = args.batch or args.recorded
    stock, stock_images, ground = audit_case(args.stock, args.frame, substituted=False, recorded=args.recorded)
    native, native_images, _ = audit_case(args.native, args.frame, substituted=True, batched=batched, recorded=args.recorded)
    comparisons = dict(native=compare_images(stock_images, native_images))
    visibility = dict(native=localize_base(stock_images, native_images, ground))
    report = dict(stock=stock, native=native, compared_to_stock=comparisons)
    if args.fallback is not None:
        fallback, fallback_images, _ = audit_case(args.fallback, args.frame, substituted=False)
        report['fallback'] = fallback
        comparisons['fallback'] = compare_images(stock_images, fallback_images)
        visibility['fallback'] = localize_base(stock_images, fallback_images, ground)
    if args.repeat_stock is not None:
        repeat, repeat_images, _ = audit_case(args.repeat_stock, args.frame, substituted=False)
        report['stock_repeat'] = repeat
        comparisons['stock_repeat'] = compare_images(stock_images, repeat_images)
        visibility['stock_repeat'] = localize_base(stock_images, repeat_images, ground)
    report['authored_inputs_match'] = all(run['authored_sha256'] == stock['authored_sha256'] for key, run in report.items()
                                          if key != 'compared_to_stock')
    report['base_visibility'] = visibility
    report['all_pixel_outputs_match'] = not any(metric['changed_pixels'] for comparison in comparisons.values()
                                                for metric in comparison.values())
    if batched:
        report['base_transition'] = dict(stock=check_base_transition(stock_images, ground),
                                         native=check_base_transition(native_images, ground))
    result = json.dumps(report, indent=2)
    (args.native / 'world-ao-comparison.json').write_text(result + '\n', encoding='utf-8')
    print(result)
    if not report['authored_inputs_match']:
        raise SystemExit('Game-owned AO inputs vary between the cases. Review world-ao-comparison.json.')
    if batched:
        for name, metrics in report['base_transition'].items():
            if metrics['winning_depth_ulp_max'] > 8 or any(value for key, value in metrics.items() if key.endswith('_mismatch')):
                raise SystemExit(f'{name} AO pixels differ from the independent expected attachment transition')
    elif not report['all_pixel_outputs_match']:
        raise SystemExit('The paired AO result has byte differences. Review world-ao-comparison.json.')


if __name__ == '__main__':
    main()
