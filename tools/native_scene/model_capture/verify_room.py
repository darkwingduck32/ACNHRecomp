"""Verify a copied-save exterior-to-room route with the standalone native viewer."""
from argparse import ArgumentParser
import json
from math import acos, degrees, isfinite
from pathlib import Path
import re
from struct import unpack_from

from ..presentation_capture.exclusive_run import (BONE, FRAME, frame_parameter_end, INSTANCE_SIZE, PUBLICATIONS, STATS, STREAM,
                                                 resident_walk, verify_launch_isolation)
from ..presentation_capture.run import verify_stream_export
from ..water_capture.direct_channel_run import viewer_frames


ROOM = re.compile(r'^native scene live room: frame (\d+) objects (\d+) instances (\d+) resident (\d+) status (\d+)$',
                  re.MULTILINE)


def door_motion(stream, house, presented):
    first = house['first_mesh'] + 2
    parts = set(range(first, house['first_mesh'] + house['mesh_count']))
    if len(parts) not in (1, 2):
        raise ValueError('the catalog has no supported rigid door')
    data = stream.read_bytes()
    offset = STREAM.size
    hinges = {}
    while offset < len(data):
        frame, flags, instances, bones, sprites = FRAME.unpack_from(data, offset)
        offset = frame_parameter_end(data, offset + FRAME.size, flags)
        poses = {}
        for index in range(instances):
            start = offset + index * INSTANCE_SIZE
            mesh, = unpack_from('<I', data, start)
            if mesh not in parts:
                continue
            pose = unpack_from('<12f', data, start + 20)
            if mesh in poses or not all(map(isfinite, pose)):
                raise ValueError(f'invalid rigid door pose at frame {frame}')
            poses[mesh] = pose
        if poses.keys() != parts:
            raise ValueError(f'door or knob missing from frame {frame}')
        hinges[frame] = poses[first]
        offset += instances * INSTANCE_SIZE + bones * BONE.size + sprites * 52
        offset += instances * 4 * (bool(flags & 4) + bool(flags & 8))
    if offset != len(data) or not hinges:
        raise ValueError('the typed archive did not contain complete door poses')

    closed = next(iter(hinges.values()))
    axes = (0, 1, 2, 4, 5, 6, 8, 9, 10)
    def swing(pose):
        trace = sum(closed[i] * pose[i] for i in axes)
        return degrees(acos(max(-1.0, min(1.0, (trace - 1) / 2))))

    displayed = set(presented)
    angles = {frame: swing(pose) for frame, pose in hinges.items() if frame in displayed}
    moving = [frame for frame, angle in angles.items() if angle >= 3]
    if len(moving) < 3 or swing(hinges[max(hinges)]) > 2:
        raise ValueError('the viewer did not show a complete door swing')
    peak = max(moving, key=angles.__getitem__)
    if angles[peak] < 30:
        raise ValueError('the viewer did not show a substantial door opening')
    return dict(door_frames_with_geometry=len(hinges), door_moving_frames_presented=len(moving),
                door_first_moving_frame=moving[0], door_last_moving_frame=moving[-1],
                door_peak_frame=peak, door_peak_degrees=angles[peak])


def verify(case, assets, viewer_log, *, require_no_vulkan=False, require_return=False, require_logical_handles=False,
           archive_exterior=False, require_no_handles=False, require_account_only=False):
    profile = json.loads(assets.with_suffix('.json').read_text(encoding='utf-8'))
    if not profile.get('room'):
        raise ValueError('the composed catalog has no room models')
    source = (case / 'stdout.log').read_text(encoding='utf-8', errors='replace')
    publications = [(int(frame), outcome) for frame, outcome in PUBLICATIONS.findall(source)]
    produced = [frame for frame, _ in publications]
    if not produced or produced != sorted(set(produced)):
        raise ValueError('the route has missing or unordered scene publications')
    first, last = publications[0][0], publications[-1][0]
    sent = [frame for frame, outcome in publications if outcome == 'sent']
    presented = viewer_frames(viewer_log.read_text(encoding='utf-8', errors='replace'), sent)
    indoors = [tuple(map(int, row)) for row in ROOM.findall(source)]
    if not indoors or any(not objects or not instances or status != 0 for _, objects, instances, _, status in indoors):
        raise ValueError('the route did not publish the room shell and furniture')
    indoor_ids = [row[0] for row in indoors]
    room_last = indoor_ids[-1]
    if (indoor_ids != sorted(set(indoor_ids)) or not presented or
            not presented[0] < indoor_ids[0] <= presented[-1] or presented[-1] != last):
        raise ValueError('expected one indoor interval after the exterior and a displayed final frame')
    room_loading = sorted(set(range(indoor_ids[0], room_last + 1)) - set(indoor_ids))
    room_steady = room_loading[-1] + 1 if room_loading else indoor_ids[0]
    exterior = [frame for frame in produced if frame < indoor_ids[0]]
    returned = [frame for frame in produced if frame > room_last]
    if exterior != list(range(first, exterior[-1] + 1)) or produced != [*exterior, *indoor_ids, *returned]:
        raise ValueError('unexpected gaps outside the room loading interval')
    return_info = {}
    loading = [*range(exterior[-1] + 1, indoor_ids[0]), *room_loading]
    resident_ids = [frame for frame, _, _, resident, _ in indoors if resident]
    if not resident_ids or resident_ids != indoor_ids[:len(resident_ids)] or (not returned and resident_ids != indoor_ids):
        raise ValueError('the resident did not remain visible during the room scene')
    if returned:
        if returned != list(range(returned[0], last + 1)) or not re.search(
                rf'^native scene live terrain: frame {returned[0]} ', source, re.MULTILINE):
            raise ValueError('the return did not resume the continuous outdoor scene')
        return_info = dict(first_return_frame=returned[0], last_return_frame=last, return_exterior_frames=len(returned))
        loading.extend(range(room_last + 1, returned[0]))
    elif require_return:
        raise ValueError('the viewer did not return to the island')
    if str(last) not in re.findall(r'^native scene channel complete (\d+)$', source, re.MULTILINE):
        raise ValueError('the live source did not close the channel at the requested frame')
    starts = re.findall(r'^native-exclusive (launch|handoff) (\d+)$', source, re.MULTILINE)
    if starts != [('launch', '0')]:
        raise ValueError('the route must bypass guest graphics from launch')
    stats = [tuple(map(int, row)) for row in STATS.findall(source)]
    stats = [row for row in stats if row[0] <= last]
    if [row[0] for row in stats] != list(range(last + 1)) or any(row[2] or row[6] for row in stats):
        raise ValueError('missing exclusive frames or unexpected guest command or counter writes')
    if any(row[4] < 1 for row in stats) or any(b[4] <= a[4] for a, b in zip(stats, stats[1:])):
        raise ValueError('the route did not bypass a guest submission on each frame')
    isolation = verify_launch_isolation(source, last, stats, require_no_vulkan=require_no_vulkan,
                                        require_logical_handles=require_logical_handles, require_no_handles=require_no_handles,
                                        require_account_only=require_account_only)

    stream = case / 'native-scene.nxf'
    with stream.open('rb') as encoded:
        _, _, _, export_start, export_count, _ = STREAM.unpack(encoded.read(STREAM.size))
    export_last = export_start + export_count - 1
    capture_first, capture_last = (first, exterior[-1]) if archive_exterior else (room_steady, room_last)
    if export_start < capture_first or export_last > capture_last or export_count < 4:
        raise ValueError('expected a complete typed scene export within the selected movement interval')
    archive = verify_stream_export(case, range(export_start, export_last + 1), profile['asset_sha256'])
    motion = resident_walk(stream, profile['first_actor_mesh'], export_start, export_last, profile['asset_sha256'])
    if archive_exterior:
        motion.update(door_motion(stream, profile['house'], presented))
    _, omitted, _, _, submits, counters, _ = stats[-1]
    return dict(first_exterior_frame=first, last_exterior_frame=exterior[-1], first_room_frame=indoor_ids[0],
                first_continuous_room_frame=room_steady, last_room_frame=room_last,
                viewer_frames=len(presented), loading_frames_without_scene=loading,
                room_frames=len(indoors), room_frames_with_resident=len(resident_ids),
                max_room_objects=max(row[1] for row in indoors),
                max_room_instances=max(row[2] for row in indoors), skipped_gpu_submits=submits,
                omitted_graphics_commands=omitted, cpu_counter_completions=counters, archive=archive,
                **motion, **isolation, **return_info)


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--case', type=Path, required=True)
    parser.add_argument('--assets', type=Path, required=True)
    parser.add_argument('--viewer-log', type=Path, required=True)
    parser.add_argument('--require-no-vulkan', action='store_true', help='Require launcher-to-room graphics isolation')
    parser.add_argument('--require-return', action='store_true', help='Require a continuous return to the island')
    parser.add_argument('--require-logical-handles', action='store_true', help='Require the CPU-only command accounting')
    parser.add_argument('--require-no-handles', action='store_true', help='Require empty command handles from launch')
    parser.add_argument('--require-account-only', action='store_true', help='Require payload-free command accounting')
    parser.add_argument('--archive-exterior', action='store_true', help='Verify exterior movement and the door swing')
    args = parser.parse_args()
    try:
        proof = json.dumps(verify(args.case, args.assets, args.viewer_log, require_no_vulkan=args.require_no_vulkan,
                                  require_return=args.require_return, require_logical_handles=args.require_logical_handles,
                                  archive_exterior=args.archive_exterior,
                                  require_no_handles=args.require_no_handles,
                                  require_account_only=args.require_account_only),
                           indent=2) + '\n'
        (args.case / 'room-proof.json').write_text(proof, encoding='utf-8')
        print(proof, end='')
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
