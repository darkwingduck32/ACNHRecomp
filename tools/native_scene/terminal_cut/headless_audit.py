"""Audit the exact terminal window and its optional physical issue decisions."""
from argparse import ArgumentParser
from configparser import ConfigParser
import json
from pathlib import Path
import re

from . import record_audit, retire_overlay
from .report import BLIT_FRAGMENT, feedback_rows, report as displayed_graph, witness


ENVIRONMENT = re.compile(r'(?<!\S)(NX_[A-Z0-9_]+)=')
ORDERED_FLAGS = ('NX_ASYNC_GPU', 'NX_PIPELINED', 'NX_PARALLEL_REPLAY', 'NX_REPLAY_THREAD',
                 'NX_PRESENT_THREAD', 'NX_VK_DEFER')
HEADLESS_CAPTURE_FLAGS = ('NX_DUMP_FRAMES', 'NX_DUMP_EVERY_S', 'NX_DUMP_TEXTURES', 'NX_DUMP_ON_TARGET',
                          'NX_DUMP_ON_FS', 'NX_DUMP_DRAW_TEXTURES', 'NX_PRESENT_TEST', 'NX_PRESENT_TEST_ALL',
                          'NX_SNAP_DRAWS', 'NX_SNAP_FS', 'NX_SNAP_FOLLOW', 'NX_SNAP_RAW', 'NX_ZERO_DRAWS', 'NX_UI_OPEN')
CHANNEL_SENT = re.compile(r'^native scene channel frame (\d+) sent$')
TERMINAL_COUNTER = re.compile(r'^terminal-witness counter (\d+) ')
TERMINAL_ISSUE = re.compile(r'^terminal-witness replay (\d+) ')
TERMINAL_OUTCOME = re.compile(r'^terminal-cut (\d+) (skip|stock) (\d+) ([a-z]+)$')


def environment(lines):
    rows = [line for line in lines if line.startswith('config: environment:')]
    if len(rows) != 1:
        raise ValueError('expected one source process environment')
    matches = list(ENVIRONMENT.finditer(rows[0]))
    options = {}
    for index, match in enumerate(matches):
        key = match[1]
        if key in options:
            raise ValueError(f'duplicate source process option {key}')
        end = matches[index + 1].start() if index + 1 < len(matches) else len(rows[0])
        options[key] = rows[0][match.end():end].strip()
    return options


def headless_present_rows(lines, expected):
    rows = {}
    for line in lines:
        if not line.startswith('terminal-headless present '):
            continue
        _, _, replay, present, texture, image, poll, due, test, framegen = line.split()
        replay, present, poll, due, test, framegen = map(int, (replay, present, poll, due, test, framegen))
        if replay in rows or present != replay + 1 or any(flag not in (0, 1) for flag in (poll, due, test, framegen)):
            raise ValueError(f'duplicate or invalid headless present at replay frame {replay}')
        if not int(texture, 16) or not int(image, 16):
            raise ValueError(f'headless presenter did not resolve the window image at replay frame {replay}')
        rows[replay] = dict(replay_frame=replay, host_present=present, guest_texture=f'0x{texture}',
                            image=f'0x{image}', live_polling=bool(poll), dump_due=bool(due),
                            timed_present_test=bool(test), framegen=bool(framegen))
    if set(rows) != set(expected):
        raise ValueError('headless present witness is incomplete')
    stock = witness(lines, expected=expected)
    by_replay = {row['frame']: row for row in stock['frames']}
    for replay, row in rows.items():
        expected_attachment = by_replay[replay]
        if any(int(row[key], 16) != int(expected_attachment[key], 16) for key in ('guest_texture', 'image')):
            raise ValueError(f'headless presenter and terminal draw resolved different images at {replay}')
    return [rows[key] for key in sorted(rows)]


def resource_observations(lines, terminal):
    rows = feedback_rows(lines)
    if rows['graphics_read_limit']:
        raise ValueError('sampled texture observation exceeded its limit')
    storage = {}
    for frame, _, _, obj, image, base, size, pool, _ in rows['texture_storage']:
        if base and size and pool:
            storage.setdefault((frame, image), set()).add((obj, base, size, pool))
    identities = {}
    for item in terminal:
        image, texture = int(item['image'], 16), int(item['guest_texture'], 16)
        possible = {r[1:] for r in storage.get((item['replay_frame'], image), ()) if r[0] == texture}
        if len(possible) != 1:
            raise ValueError(f'expected one terminal storage incarnation at replay frame {item["replay_frame"]}')
        identities[texture, image] = possible.pop()
    images = {image for _, image in identities}
    ranges = set(identities.values())

    def overlaps(base, size, pool):
        # A conflicting pool identity does not erase overlap in the observed GPU address range.
        return bool(base and size and pool and any(base < b + n and b < base + size for b, n, _ in ranges))

    def sample_matches(frame, image):
        return image in images or any(overlaps(b, n, p) for _, b, n, p in storage.get((frame, image), ()))

    graphics = [row for row in rows['graphics_read'] if sample_matches(row[0], row[5])]
    compute = [row for row in rows['compute_sample'] if sample_matches(row[0], row[6])]
    copies = [row for row in rows['terminal_copy_source'] if row[4] in images or overlaps(*row[5:8])]
    storage_bindings = [row for row in rows['terminal_storage_image'] if row[4] in images or overlaps(*row[5:8])]
    snapshots = rows['terminal_proof_snapshot']
    window_snapshots = [row for row in snapshots if sample_matches(row[0], row[3])]
    unresolved_snapshots = [row for row in snapshots if not storage.get((row[0], row[3]))]
    aliases = {(obj, image) for (_, image), observations in storage.items()
               for obj, b, n, p in observations
               if (obj, image) not in identities and overlaps(b, n, p)}
    explicit = ('texture_copy_record', 'texture_copy_queued', 'album_texture', 'album_cpu_pixels', 'jpeg_handoff')
    last = max(item['replay_frame'] for item in terminal)
    refreshes = []
    for item in terminal:
        image = int(item['image'], 16)
        texture = int(item['guest_texture'], 16)
        refresh_frame = item['replay_frame'] + len(terminal)
        targets = [r for r in rows['render_target'] if r[0] == refresh_frame and r[3:6] == (texture, image, 0x25)]
        later = [r for r in rows['graphics_read'] if r[0] == refresh_frame and r[3] == BLIT_FRAGMENT and r[6] == image]
        if (len(targets) == len(later) == 1 and targets[0][1] < later[0][1] and refresh_frame > last and
                (texture, *identities[texture, image]) in storage.get((refresh_frame, image), ())):
            refreshes.append(dict(replay_frame=refresh_frame, guest_texture=item['guest_texture'], image=item['image']))
    return dict(window_storage_ranges=len(ranges), graphic_samples=len(graphics), compute_samples=len(compute),
                texture_copy_candidates=len(copies), storage_image_candidates=len(storage_bindings),
                upstream_proof_snapshots=len(snapshots), window_snapshot_candidates=len(window_snapshots),
                unresolved_proof_snapshots=len(unresolved_snapshots),
                other_observed_storage_aliases=len(aliases), stock_ring_refreshes=refreshes,
                observed_nodes={kind: len(rows[kind]) for kind in ('render_target', 'texture_storage', 'graphics_read',
                                                                   'compute_sample')},
                explicit_cpu_paths={kind: len(rows[kind]) for kind in explicit},
                observed_effects={kind: len(rows[kind]) for kind in
                                  ('counter_origin', 'counter_read', 'compute_writeback', 'fence')})


def source_at_issue(lines, replay_frames):
    publications, opening_counters, issues = {}, {}, {}
    for number, line in enumerate(lines):
        if match := CHANNEL_SENT.match(line):
            source = int(match[1])
            if source in publications:
                raise ValueError(f'duplicate source publication at frame {source}')
            publications[source] = number
        elif match := TERMINAL_COUNTER.match(line):
            frame = int(match[1])
            if frame in opening_counters:
                raise ValueError(f'duplicate terminal opening counter at frame {frame}')
            opening_counters[frame] = number
        elif match := TERMINAL_ISSUE.match(line):
            replay = int(match[1])
            if replay in issues:
                raise ValueError(f'duplicate terminal issue at frame {replay}')
            issues[replay] = number
    timing = []
    for replay in replay_frames:
        opening = opening_counters.get(replay)
        issue = issues.get(replay)
        if opening is None or issue is None or opening >= issue:
            raise ValueError(f'expected an opening counter before terminal issue at frame {replay}')
        publication = publications.get(replay - 1)
        timing.append(dict(replay_frame=replay, expected_source=replay - 1,
                           published_before_opening_counter=publication is not None and publication < opening,
                           published_before_issue=publication is not None and publication < issue))
    return timing


def decisions(lines, expected, requested):
    outcomes = {}
    for line in lines:
        if not line.startswith('terminal-cut '):
            continue
        match = TERMINAL_OUTCOME.fullmatch(line)
        if not match:
            raise ValueError(f'unknown terminal issue decision: {line}')
        frame, outcome, preceding, reason = match.groups()
        frame, preceding = int(frame), int(preceding)
        if frame in outcomes or preceding != frame - 1 or (outcome == 'skip') != (reason == 'qualified'):
            raise ValueError(f'inconsistent terminal issue decision at frame {frame}')
        outcomes[frame] = dict(replay_frame=frame, predecessor=preceding, outcome=outcome, reason=reason)
    if requested in ('1', 'force-stock') and set(outcomes) != set(expected):
        raise ValueError('missing or out-of-scope terminal issue decision')
    if requested == 'force-stock' and any(row['reason'] != 'forced' for row in outcomes.values()):
        raise ValueError('forced stock recorded an unexpected result')
    if requested not in ('1', 'force-stock') and outcomes:
        raise ValueError('terminal issue experiment ran without an explicit opt-in')
    return [outcomes[key] for key in sorted(outcomes)]


def audit(lines, channel, viewer, settings, *, short_witness=None, prior_feedback=None):
    env = environment(lines)
    first, last = channel['first'], channel['last']
    ids = list(range(first, last + 1))
    if (not ids or channel['sent'] != len(ids) or channel['busy'] != 0 or channel['first_sent'] != first or
        channel['last_sent'] != last or viewer['IDs'] != ids or viewer['viewed'] != len(ids)):
        raise ValueError('external viewer did not confirm consecutive accepted source frames')
    if env.get('NX_NATIVE_SCENE_CHANNEL') != channel['channel'] or env.get('NX_HEADLESS') != '1' or not channel['headless_source']:
        raise ValueError('case did not use the exact headless external-channel route')
    if any(env.get(key) != '0' for key in ORDERED_FLAGS):
        raise ValueError('case did not force the ordered source submit and present routes')
    blockers = []
    if env.get('NX_LIVE') != '0':
        blockers.append('live dump_frames polling can introduce a pixel readback after replay')
    if enabled := [key for key in HEADLESS_CAPTURE_FLAGS if key in env]:
        blockers.append(f'headless capture or test options require terminal pixels ({", ".join(enabled)})')
    if env.get('NX_FRAMEGEN') != '0':
        blockers.append('frame generation can be enabled through the live configuration before present')
    exact = []
    resources = None
    publication = None
    expected = range(short_witness[0], short_witness[1] + 1) if short_witness else ()
    outcomes = decisions(lines, expected, env.get('NX_TERMINAL_HEADLESS_CUT', '0'))
    swapchains = sum('nvn/vk: swapchain ' in line for line in lines)
    if outcomes and (env.get('NX_TERMINAL_CLOSED_INPUT') != '1' or swapchains):
        raise ValueError('terminal experiment requires an explicit closed-input source without a swapchain')
    if short_witness:
        start, stop = short_witness
        exact = headless_present_rows(lines, range(start, stop + 1))
        resources = resource_observations(lines, exact)
        publication = source_at_issue(lines, range(start, stop + 1))
        if any(row['live_polling'] or row['dump_due'] or row['timed_present_test'] or row['framegen'] for row in exact):
            blockers.append('headless witness observed terminal-pixel use after replay')
    else:
        blockers.append('exact acquired-texture and terminal-replay identity has not been measured in this headless run')
    if not publication:
        blockers.append('terminal issue has no exact source-publication admission witness yet')
    missing_predecessors = [row['replay_frame'] for row in publication or () if not row['published_before_issue']]
    if (not resources or
        any(resources[key] for key in ('graphic_samples', 'compute_samples', 'texture_copy_candidates',
                                       'window_snapshot_candidates', 'unresolved_proof_snapshots',
                                       'storage_image_candidates', 'other_observed_storage_aliases')) or
        any(resources['explicit_cpu_paths'].values()) or
        len(resources['stock_ring_refreshes']) != len(exact)):
        blockers.append('the closed window needs an alias-free reader trace and a stock refresh of every ring slot')
    for row in outcomes:
        if row['outcome'] == 'skip' and (blockers or row['replay_frame'] in missing_predecessors):
            raise ValueError(f'terminal issue was skipped without closed-window evidence: {blockers}, '
                             f'missing predecessors at {missing_predecessors}')
    recording = record_audit.audit(lines, outcomes, expected, enabled=env.get('NX_TERMINAL_RECORD_MARKER') == '1')
    retired = retire_overlay.verify_retirement(lines, outcomes, recording, exact,
                                               enabled=env.get('NX_TERMINAL_RETIRE_REPLAY') == '1')
    return dict(headless_source=True, first_source=first, last_source=last, viewer_presents=len(ids),
                window_swapchain_creations=swapchains,
                live_files_setting=env.get('NX_LIVE'), configured_framegen=settings.get('video', 'frame_gen', fallback=''),
                headless_witness=exact, resource_observations=resources, source_publication=publication,
                missing_predecessors=missing_predecessors,
                earlier_displayed_graph=prior_feedback, terminal_decisions=outcomes, terminal_recording=recording,
                terminal_retirement=retired,
                terminal_draw_cut_enabled=any(row['outcome'] == 'skip' for row in outcomes), blockers=blockers)


def summarize_prior(path):
    with path.open(encoding='utf-8', errors='replace') as file:
        lines = list(file)
    earlier = displayed_graph(lines)
    rows = feedback_rows(lines)
    return dict(window_slots=earlier['distinct_window_slots'], replay_frames=earlier['acquired_frames'],
                sampled_graphics_edges=len(rows['graphics_read']), sampled_compute_edges=len(rows['compute_sample']))


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('case', type=Path)
    parser.add_argument('--displayed-feedback', type=Path)
    parser.add_argument('--witness', type=int, nargs=2, metavar=('FIRST', 'LAST'))
    parser.add_argument('--require-outcome', choices=('qualified', 'forced'),
                        help='Require every observed candidate to report this decision')
    args = parser.parse_args()
    try:
        settings = ConfigParser()
        with (args.case / 'config.ini').open(encoding='utf-8-sig') as config:
            settings.read_file(config)
        result = audit((args.case / 'stdout.log').read_text(encoding='utf-8', errors='replace').splitlines(),
                       json.loads((args.case / 'native-channel.json').read_text(encoding='utf-8-sig')),
                       json.loads((args.case / 'viewer-proof.json').read_text(encoding='utf-8-sig')), settings,
                       short_witness=args.witness,
                       prior_feedback=summarize_prior(args.displayed_feedback) if args.displayed_feedback else None)
        if args.require_outcome and (not result['terminal_decisions'] or
                                     any(row['reason'] != args.require_outcome for row in result['terminal_decisions'])):
            raise ValueError(f'incomplete {args.require_outcome} terminal issue result')
        print(json.dumps(result, indent=2))
    except (OSError, ValueError, KeyError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
