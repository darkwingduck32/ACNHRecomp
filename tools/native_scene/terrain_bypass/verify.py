"""Compare the hybrid's real in-pass pixel changes with owned terrain coverage."""
import argparse
import json
from pathlib import Path
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
sys.path.insert(0, str(ROOT))
from tools.native_scene.bfres_geometry import decode_geometry
from tools.native_scene.camera import vulkan_view_projection
from tools.native_scene.capture import read_capture

OUTCOMES = ("drawn", "span", "camera", "state", "attachment", "pipeline", "allocation", "forced_fallback", "drum")
MASK_PLANES = np.array(((1, 0, 0, 1), (-1, 0, 0, 1), (0, 1, 0, 1), (0, -1, 0, 1),
                        (0, 0, 1, 0), (0, 0, -1, 1)), dtype=np.float64)


def project(triangle, width, height):
    polygon = list(triangle)
    for plane in MASK_PLANES:
        if not polygon:
            return []
        clipped = []
        previous = polygon[-1]
        distance = plane @ previous
        for current in polygon:
            next_distance = plane @ current
            if (distance < 0) != (next_distance < 0):
                clipped.append(previous + distance / (distance - next_distance) * (current - previous))
            if next_distance >= 0:
                clipped.append(current)
            previous, distance = current, next_distance
        polygon = clipped
    if any(v[3] <= 0 for v in polygon):
        return []
    return [((v[0] / v[3] + 1) * width / 2, (v[1] / v[3] + 1) * height / 2) for v in polygon]


def deform_world(world, values):
    x, y, z = (world[:, i].copy() for i in range(3))
    x_frequency, x_amplitude, z_frequency, z_amplitude, angle, offset, intensity, radius_base = values

    def wave(t):
        return np.cos(t) ** 2 * np.cos(3 * t) * np.cos(5 * t)

    world[:, 0] = x + 0.5 * x_amplitude * wave(z * z_frequency)
    z += 0.5 * z_amplitude * wave(x * x_frequency)
    world[:, 2] = z
    if angle and intensity:
        radius = radius_base / angle
        t = np.deg2rad((z + offset) * angle) / 160
        h = y + radius
        world[:, 1] += intensity * (h * np.cos(t) - radius - y)
        world[:, 2] += intensity * (h * np.sin(t) - z)


def expected_coverage(rows, frame, parent, start, end, count, *, drum=False,
                      geometry=("FldUnit", "Base_0", "Base_0__mGrass")):
    view_caller = 0x7A8830 if drum else 0x374B944
    view = {r.floats(0, 12) for r in rows if r.frame == frame and r.kind == 3 and r.fields[2] == view_caller}
    projection = {r.floats(0, 16) for r in rows if r.frame == frame and r.kind == 4 and r.fields[2] in (0x3883AB0, 0x37E567C)
                  and r.floats(17, 1)[0] == 100000 and abs(r.floats(22, 1)[0] - 16 / 9) < 1e-5}
    if len(view) != 1 or len(projection) != 1:
        raise ValueError("Expected exactly one verified camera")
    if drum:
        parameters = {row.floats(0, 8) for row in rows if row.frame == frame and row.kind == 50}
        if len(parameters) != 1:
            raise ValueError("Expected exactly one authored terrain deformation")
        drum_parameters = parameters.pop()
    camera = np.array(vulkan_view_projection(view.pop(), projection.pop())).reshape(4, 4)
    sequence = {r.fields[0] for r in rows if r.kind == 12 and r.fields[1] == parent and start <= r.fields[3] <= end}
    producers, instances = {}, []
    for row in rows:
        if row.frame != frame:
            continue
        if row.kind == 1:
            producers[row.fields[:2]] = row.floats(0, 12)
        elif row.kind == 8 and row.fields[0] in sequence:
            instances.append(producers[row.fields[1:3]])
    if len(instances) != count:
        raise ValueError(f"Expected {count} exact source transforms, found {len(instances)}")
    archive, model, shape = geometry
    asset = decode_geometry(ROOT / f"private/game/romfs/Model/{archive}.Nin_NX_NVN.zs",
                            "output.bfres", model, shape, 0)
    positions = np.c_[np.array(asset.positions), np.ones(len(asset.positions))]
    triangles = np.array(asset.indices).reshape(-1, 3)
    width, height = 1280, 720
    mask = Image.new("L", (width, height))
    draw = ImageDraw.Draw(mask)
    for transform in instances:
        world = np.c_[positions @ np.array(transform).reshape(3, 4).T, np.ones(len(positions))]
        if drum:
            deform_world(world, drum_parameters)
        clip = world @ camera.T
        for triangle in triangles:
            area = project(clip[triangle], width, height)
            if area:
                draw.polygon(area, fill=255)
    return mask


def accounting(rows, target, span):
    def at_frame(kind, frame):
        return [row for row in rows if row.kind == kind and row.frame == frame]

    accepted = at_frame(8, target)
    sequences = {r.fields[0] for r in accepted}
    records = {r.fields[0] for r in at_frame(9, target)}
    members = at_frame(16, target)
    compact = {r.fields[0] for r in members}
    markers = sum(r.subtype == 0 for r in members)
    seals = {r.fields[0] for r in rows if r.kind == 12 and r.fields[1] == span.fields[1]}
    replay = [r for r in rows if r.kind == 10 and r.fields[1] == span.fields[1]]
    stock = {r.fields[0] for r in replay}
    if records & compact or sequences != records | compact or sequences != seals:
        raise ValueError("The physical recording and the marker must account for every accepted call")
    expected_stock = sequences if span.subtype else sequences - (compact if members else {
        r.fields[0] for r in rows if r.kind == 12 and r.fields[1] == span.fields[1]
        and span.fields[3] <= r.fields[3] <= span.fields[4]
    })
    if stock != expected_stock or len(replay) != len(stock) or any(r.word(6) != 1 or r.word(7) != 1 for r in replay):
        raise ValueError("Stock replay did not execute the expected original leaves exactly once")
    if span.subtype and members:
        compact_replay = [r for r in replay if r.fields[0] in compact]
        if [r.fields[0] for r in compact_replay] != [r.fields[0] for r in members]:
            raise ValueError("Fallback changed the order of the compact member calls")
        for recorded, replayed in zip(members, compact_replay):
            if recorded.fields[1] != replayed.fields[2] or recorded.fields[3:5] != (
                    replayed.fields[3], replayed.fields[5]):
                raise ValueError("Fallback changed the recorded child handle or incarnation")
    prev, = at_frame(11, target - 1)
    now, = at_frame(11, target)
    labels = ("lists_ended", "logical_commands", "guest_calls", "unknown_records", "physical_commands", "cut_calls")
    totals = dict(zip(labels, (a - b for a, b in zip(now.fields, prev.fields))))
    savings = 2 * len(members) - markers
    if totals["logical_commands"] - totals["physical_commands"] != savings:
        raise ValueError("Physical recording delta does not match the exact bind and call contribution")
    return dict(guest_attempts=len(sequences), physical_stock_calls=len(records), physical_native_markers=markers,
                compact_members=len(members), compact_recording_savings=savings, stock_replayed_leaves=len(stock),
                **totals)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("case", type=Path)
    parser.add_argument("--expect-fallback", action="store_true")
    args = parser.parse_args()
    capture = read_capture(args.case / "scene.raw")
    spans = [r for r in capture.rows if r.kind == 15]
    report = [dict(outcome=OUTCOMES[r.subtype], recording_frame=r.fields[2], replay_frame=r.frame,
                   count=r.fields[5], depth_func=r.word(0), blending=r.word(1), channel_mask=r.word(2), mode=r.word(3),
                   cull=r.word(4), raster_bits=r.word(5), color_format=r.word(6), depth_format=r.word(7),
                   legacy=bool(r.word(8)), compare=r.word(9), pass_open_stamp=bool(r.word(10)),
                   viewport=[r.word(i) for i in range(11, 15)], scissor=[r.word(i) for i in range(15, 19)],
                   depth_marker=bool(r.word(21)))
              for r in spans]
    target = args.case / "hybrid-report.json"
    target.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    expected = OUTCOMES.index("forced_fallback") if args.expect_fallback else 0
    if len(spans) != 1 or spans[0].subtype != expected:
        raise ValueError(f"Expected one {OUTCOMES[expected]} span, got {report}")
    span = spans[0]
    report[0].update(accounting(capture.rows, capture.frame, span))
    if args.expect_fallback:
        target.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
        print(json.dumps(report))
        return
    before = np.asarray(Image.open(args.case / "frames/00000_d0000000.ppm").convert("RGB"))
    after = np.asarray(Image.open(args.case / "frames/00000_d0000001.ppm").convert("RGB"))
    _, parent, _, start, end, count = span.fields
    coverage = expected_coverage(capture.rows, capture.frame, parent, start, end, count)
    changed = np.any(before != after, axis=2)
    marker = (after[:, :, 0] >= 247) & (after[:, :, 1] <= 5) & (after[:, :, 2] >= 247)
    outside = changed & (np.asarray(coverage.filter(ImageFilter.MaxFilter(5))) == 0)
    result = dict(changed_pixels=int(changed.sum()), expected_pixels=int(np.count_nonzero(coverage)),
                  marker_pixels=int((changed & marker).sum()), out_of_bounds_changes=int(outside.sum()))
    coverage.save(args.case / "owned-coverage.png")
    Image.fromarray(changed).save(args.case / "in-pass-changed-mask.png")
    report[0].update(result)
    target.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(report))
    if not result["marker_pixels"] or result["marker_pixels"] != result["changed_pixels"] or result["out_of_bounds_changes"]:
        raise ValueError("Native color changed unexpected pixels")


if __name__ == "__main__":
    main()
