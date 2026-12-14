"""Track the observed bloom suffix through masked pixels, scratch mips, and tonemapping."""
from argparse import ArgumentParser
from collections import defaultdict
import json
from pathlib import Path

from .report import feedback_rows


BLOOM_MASK = 0x874C2CC5E3170326
BLOOM_COMPOSE = 0x3AAAAB7DD9C39077
BLUR_HORIZONTAL = 0x39544C79F3E81789
BLUR_VERTICAL = 0x697445F325DAE0BB
TONE_MAPPING = 0x64AE17E74CC3B846


def analyze(lines):
    rows = feedback_rows(lines)
    if rows['graphics_read_limit']:
        raise ValueError('The graphics graph exceeded its capture limit')
    storage = defaultdict(set)
    frame_storage = defaultdict(set)
    for frame, _, _, obj, image, base, size, pool, _ in rows['texture_storage']:
        storage[image].add((base, size, pool))
        frame_storage[frame, image].add((obj, base, size, pool))
    target_views = defaultdict(set)
    for _, _, _, _, image, fmt, depth, extent, subresource in rows['render_target']:
        target_views[image].add((fmt, bool(depth), extent >> 32, extent & 0xffffffff, subresource))

    reports = []
    identities = set()
    object_roles = defaultdict(set)
    for frame in sorted({row[0] for row in rows['graphics_read'] if row[3] == TONE_MAPPING}):
        edges = [row for row in rows['graphics_read'] if row[0] == frame]
        tone = [row for row in edges if row[3] == TONE_MAPPING]
        color, = {row[6] for row in tone}
        seed, = [row for row in edges if row[3] == BLOOM_MASK and row[6] in {item[5] for item in tone}]
        _, seed_time, _, _, _, mask_input, bloom, *_ = seed
        horizontal = {row[6] for row in edges if row[3] == BLUR_HORIZONTAL and row[5] == bloom}
        vertical = {row[5] for row in edges if row[3] == BLUR_VERTICAL and row[6] == bloom}
        compose = [row for row in edges if row[3] == BLOOM_COMPOSE and row[5] == row[6] == bloom]
        if horizontal != vertical or len(horizontal) != 4 or len(compose) != 1:
            raise ValueError(f'Expected a closed bloom ping-pong chain at frame {frame}')
        images = {bloom, *horizontal}
        identities.add(frozenset(images))
        attachments = [row for row in rows['render_target'] if row[0] == frame and row[4] in images]
        first_write = min(row[1] for row in attachments)
        if any(row[6] or row[5] != 0x61 for row in attachments):
            raise ValueError(f'Unexpected bloom attachment format at frame {frame}')
        if not first_write < seed_time < compose[0][1] < min(row[1] for row in tone):
            raise ValueError(f'Unexpected bloom ordering at frame {frame}')
        mask_targets = [row for row in rows['render_target']
                        if row[0] == frame and first_write <= row[1] < seed_time]
        if (len(mask_targets) != 2 or mask_targets[0][4] != bloom or
                any(row[5:] != (0x61, 0, 320 << 32 | 180, 0) for row in mask_targets)):
            raise ValueError(f'Unexpected bloom-mask attachments at frame {frame}')
        secondary = mask_targets[1][4]
        role_rows = {}
        for role, image in (('input', mask_input), ('primary', bloom), ('secondary', secondary)):
            ((obj, base, size, pool),) = frame_storage[frame, image]
            object_roles[obj].add(role)
            role_rows[role] = dict(texture=hex(obj), image=hex(image), base=hex(base), size=hex(size), pool=hex(pool))
        color_ranges = sorted((int(row['base'], 16), int(row['size'], 16)) for row in role_rows.values())
        if any(base + size > following for (base, size), (following, _) in zip(color_ranges, color_ranges[1:])):
            raise ValueError(f'Bloom-mask input and output allocations overlap at frame {frame}')
        secondary_reads = ([row for row in edges if row[5] == secondary] +
                           [row for row in rows['compute_sample'] if row[0] == frame and row[6] == secondary])
        external = [(row[3], row[5], row[6]) for row in edges if row[5] in images and row[6] not in images]
        compute = [row for row in rows['compute_sample'] if row[0] == frame and row[6] in images]
        previous_reads = [row for row in edges if row[5] in images and row[1] < first_write]
        stencil_or_depth = {row[4] for row in rows['render_target'] if row[0] == frame and row[6]}
        aliasing = set()
        for own_image in images:
            ((own_base, own_bytes, _),) = storage[own_image]
            for image, regions in storage.items():
                if image in images:
                    continue
                if any(own_base < base + size and base < own_base + own_bytes for base, size, _ in regions):
                    aliasing.add((own_image, image))
        affected = {alias for _, alias in aliasing}
        shadow_images = affected & stencil_or_depth
        for image in shadow_images:
            ((obj, _, _, _),) = frame_storage[frame, image]
            object_roles[obj].add('depth-alias')
        late_alias_reads = [row for row in edges if row[5] in affected and row[1] > first_write]
        shadow_reads = [row for row in edges if row[5] in shadow_images]
        reports.append(dict(frame=frame, bloom_image=hex(bloom), tone_output=hex(color), mask_source=hex(mask_input),
                            begins=len(attachments), gaussian_pairs=len(horizontal), prior_image_reads=len(previous_reads),
                            sampled_compute_uses=len(compute), external_reads=[[hex(k) for k in row] for row in external],
                            bloom_scratch_aliases=len(aliasing), depth_aliases=sorted(map(hex, shadow_images)),
                            mask_roles=role_rows, secondary_reads=len(secondary_reads),
                            depth_alias_reads_before_mask=sum(row[1] < first_write for row in shadow_reads),
                            depth_alias_reads_after_mask=sum(row[1] >= first_write for row in shadow_reads),
                            late_alias_reads=[[hex(k) for k in (row[3], row[5], row[6])]
                                              for row in late_alias_reads]))
    if not reports:
        raise ValueError('No bloom contribution to the tonemapping output was observed')
    bloom_images = set().union(*identities)
    return dict(frames=reports, distinct_image_sets=len(identities),
                reused_guest_objects={hex(obj): sorted(roles) for obj, roles in object_roles.items() if len(roles) > 1},
                bloom_views={hex(k): sorted(v) for k, v in target_views.items() if k in bloom_images})


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('trace', type=Path)
    args = parser.parse_args()
    try:
        with args.trace.open(encoding='utf-8', errors='replace') as lines:
            print(json.dumps(analyze(lines), indent=2))
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
