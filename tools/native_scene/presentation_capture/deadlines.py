"""Join the Windows source pacing and viewer transfer traces by source frame ID."""
from math import ceil
from pathlib import Path
from struct import Struct


SOURCE_ROW = Struct('<5Q')  # Frame, budget, deadline, ready for pacing, released by pacing.
VIEWER_ROW = Struct('<3Q')  # Frame, viewer received, present queued and transfer complete.
PRESENT_STAGE_ROW = Struct('<9Q')  # Legacy capture with only host timestamps.
PRESENT_STAGE_HEADER = b'NXP1'
PRESENT_STAGE_GPU_ROW = Struct('<10Q')
PRESENT_STAGE_SHADOW_HEADER = b'NXP2'
PRESENT_STAGE_SHADOW_ROW = Struct('<11Q')
GPU_TIME_UNAVAILABLE = (1 << 64) - 1
PRESENT_STAGES = ('frame_input', 'reuse_wait', 'acquire', 'render_submission', 'transfer_submission',
                  'present_call', 'completion_wait')


def read_trace(path, row):
    return decode_trace(path, row, path.read_bytes())


def decode_trace(path, row, contents):
    if not contents or len(contents) % row.size:
        raise ValueError(f'Incomplete deadline trace {path}')
    frames = {}
    previous = -1
    for frame, *payload in row.iter_unpack(contents):
        if frame <= previous:
            raise ValueError(f'Deadline trace {path} has a repeated or out-of-order frame {frame}')
        frames[frame] = payload
        previous = frame
    return frames


def read_present_stage_trace(path):
    contents = path.read_bytes()
    if contents.startswith(PRESENT_STAGE_SHADOW_HEADER):
        return decode_trace(path, PRESENT_STAGE_SHADOW_ROW, contents[len(PRESENT_STAGE_SHADOW_HEADER):])
    if contents.startswith(PRESENT_STAGE_HEADER):
        return decode_trace(path, PRESENT_STAGE_GPU_ROW, contents[len(PRESENT_STAGE_HEADER):])
    return decode_trace(path, PRESENT_STAGE_ROW, contents)


def statistics(values):
    ordered = sorted(values)
    return {f'p{percent:02}_ms': ordered[ceil(len(ordered) * percent / 100) - 1] / 1e6
            for percent in (1, 50, 95, 99)}


def describe_slack(values):
    return dict(**statistics(values), minimum_ms=min(values) / 1e6,
                p99_deficit_ms=statistics(-value for value in values)['p99_ms'],
                missed_frames=sum(value < 0 for value in values))


def summarize_present_stages(source_path: Path, stages_path: Path, first: int, last: int):
    source = read_trace(source_path, SOURCE_ROW)
    stages = read_present_stage_trace(stages_path)
    elapsed = {name: [] for name in PRESENT_STAGES}
    late = {name: [] for name in PRESENT_STAGES}
    bottlenecks = {name: 0 for name in PRESENT_STAGES}
    gpu, late_gpu, shadow, late_shadow = [], [], [], []
    for frame in range(first, last + 1):
        if frame not in stages:
            continue
        stamps = stages[frame][:8]
        if frame not in source or not source[frame][1] or any(b < a for a, b in zip(stamps, stamps[1:])):
            raise ValueError(f'Invalid presentation stage timestamps at source frame {frame}')
        durations = dict(zip(PRESENT_STAGES, (b - a for a, b in zip(stamps, stamps[1:])), strict=True))
        for name, duration in durations.items():
            elapsed[name].append(duration)
        missed = stamps[-1] > source[frame][1]
        if len(stages[frame]) > 8 and stages[frame][8] != GPU_TIME_UNAVAILABLE:
            gpu.append(stages[frame][8])
            if missed:
                late_gpu.append(gpu[-1])
        if len(stages[frame]) > 9 and stages[frame][9] != GPU_TIME_UNAVAILABLE:
            shadow.append(stages[frame][9])
            if missed:
                late_shadow.append(shadow[-1])
        if missed:
            for name, duration in durations.items():
                late[name].append(duration)
            bottlenecks[max(durations, key=durations.__getitem__)] += 1
    if not elapsed['frame_input']:
        raise ValueError('No presentation stage samples in the requested deadline window')
    return dict(frames=len(elapsed['frame_input']), late_frames=len(late['frame_input']),
                durations={name: statistics(values) for name, values in elapsed.items()},
                late_durations={name: statistics(values) for name, values in late.items()} if late['frame_input'] else {},
                longest_stage_on_late_frames={name: count for name, count in bottlenecks.items() if count},
                gpu_samples=len(gpu), gpu_render_time=statistics(gpu) if gpu else None,
                late_gpu_render_time=statistics(late_gpu) if late_gpu else None,
                gpu_shadow_samples=len(shadow), gpu_shadow_casters_time=statistics(shadow) if shadow else None,
                late_gpu_shadow_casters_time=statistics(late_shadow) if late_shadow else None)


def summarize(source_path: Path, viewer_path: Path, first: int, last: int):
    source = read_trace(source_path, SOURCE_ROW)
    viewer = read_trace(viewer_path, VIEWER_ROW)
    if first > last or any(frame not in source for frame in range(first - 1, last + 1)):
        raise ValueError('Source pacing trace does not cover the requested deadline window')
    budgets, cadence, source_offset, source_slack = [], [], [], []
    viewer_work, pipeline_offset, viewer_slack, combined_slack, missing = [], [], [], [], []
    viewer_cadence, receive_offset = [], []
    prior_complete = viewer[first - 1][1] if first - 1 in viewer else None
    for frame in range(first, last + 1):
        budget, due, ready, release = source[frame]
        prior_release = source[frame - 1][3]
        if not budget or not due or not prior_release <= ready <= release:
            raise ValueError(f'Invalid pacing timestamps at source frame {frame}')
        budgets.append(budget)
        cadence.append(release - prior_release)
        source_offset.append(ready - prior_release)
        source_slack.append(due - ready)
        if frame not in viewer:
            missing.append(frame)
            continue
        received, complete = viewer[frame]
        if not prior_release <= received <= complete:
            raise ValueError(f'Invalid viewer timestamps at source frame {frame}')
        if prior_complete is not None:
            if complete < prior_complete:
                raise ValueError(f'Out-of-order viewer completion at source frame {frame}')
            viewer_cadence.append(complete - prior_complete)
        prior_complete = complete
        combined_ready = max(ready, complete)
        receive_offset.append(received - prior_release)
        viewer_work.append(complete - received)
        pipeline_offset.append(combined_ready - prior_release)
        viewer_slack.append(due - complete)
        combined_slack.append(due - combined_ready)
    if not combined_slack:
        raise ValueError('No viewer frames in the requested deadline window')
    return dict(first=first, last=last, source_frames=last - first + 1, viewer_frames=len(viewer_work),
                budget_ms=sorted({budget / 1e6 for budget in budgets}), frame_time=statistics(cadence),
                source_ready_offset=statistics(source_offset), source_deadline_slack=describe_slack(source_slack),
                viewer_frame_interval=statistics(viewer_cadence) if viewer_cadence else None,
                viewer_frame_interval_samples=len(viewer_cadence), viewer_receive_offset=statistics(receive_offset),
                viewer_work_time=statistics(viewer_work), viewer_deadline_slack=describe_slack(viewer_slack),
                pipeline_ready_offset=statistics(pipeline_offset), pipeline_deadline_slack=describe_slack(combined_slack),
                missing_viewer_frames=missing, missed_or_missing_frames=len(missing) + sum(s < 0 for s in combined_slack))
