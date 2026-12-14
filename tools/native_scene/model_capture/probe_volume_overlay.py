"""Install the evaluated greenhouse probe observer on a composed scene producer."""

from argparse import ArgumentParser
import json
from pathlib import Path

from ..reference_capture.overlay import ROOT, verify_inputs
from .home_room_probe_overlay import find_header, read, rebased

SCHEDULER = "code_1257.cpp"
SCHEDULER_CALL = "x30 = NXB + 0x398f280ull;"
OBSERVER = "native_scene::observe_greenhouse_probe_face("
WORDS = ((0x398EAD0, 0x6DB82BEC), (0x398F37C, 0x97FD7DA9), (0x398F27C, 0x97FD7F4D))


def attach_probe_volume_observer(source: str, analysis: Path, capture_header: Path) -> str:
    if OBSERVER in source:
        raise ValueError("The scheduler already observes greenhouse probe faces")
    with analysis.open("rb") as main:
        for offset, expected in WORDS:
            main.seek(offset)
            if int.from_bytes(main.read(4), "little") != expected:
                raise ValueError(f"Unexpected room probe program at {offset:#x}")
    lines = source.splitlines(keepends=True)
    sites = [i for i, line in enumerate(lines) if SCHEDULER_CALL in line and "main_038EEFB0(c);" in line]
    if len(sites) != 1:
        raise ValueError("The room probe evaluator call could not be identified")
    i, = sites
    lines.insert(i, """    if (static const char* room_probe = std::getenv("NX_NATIVE_SCENE_GREENHOUSE_PROBE");
        room_probe && room_probe[0] == '1' && room_probe[1] == 0)
        native_scene::observe_greenhouse_probe_face(native_capture::read_metadata,
            native_capture::frame(), x23, uint32_t(x21), uint32_t(x24), x31 + 0x370, NXB);
""")
    header = Path(__file__).with_name("native_room_probe_visibility.h")
    return f'#include "{capture_header.as_posix()}"\n#include "{header.as_posix()}"\n#include <cstdlib>\n' + "".join(lines)


def install(source: Path, game: Path, generated: Path):
    source, game, generated = source.resolve(), game.resolve(), generated.resolve()
    analysis = game / 'analysis/main.bin'
    verify_inputs(game / 'exefs/main', analysis)
    manifest = source / 'mapping.json'
    mapping = json.loads(read(manifest))
    primary_name = 'code_1245.cpp'
    if primary_name not in mapping:
        raise ValueError('Compose the room scene producer before adding the greenhouse probe')
    primary = Path(mapping[primary_name]).resolve()
    publication = find_header(primary, 'live_capture.h', set())
    capture = find_header(primary, 'native_capture.h', set())
    if (not publication or 'native_room_live::publish_greenhouse_probe(' not in read(publication) or
            '#define NX_COMPILED_NATIVE_LIVE_ROOM' not in read(primary) or not capture):
        raise ValueError('The composed producer must publish evaluated greenhouse room data')

    scheduler = Path(mapping.get(SCHEDULER, generated / SCHEDULER)).resolve()
    hooked = attach_probe_volume_observer(rebased(scheduler, read(scheduler)), analysis, capture)
    rebuild_file = source / 'rebuild.json'
    rebuilt = set(json.loads(read(rebuild_file))) if rebuild_file.is_file() else None
    destination = source / SCHEDULER
    destination.write_text(hooked, encoding='utf-8')
    mapping[SCHEDULER] = str(destination)
    manifest.write_text(json.dumps(mapping, indent=2) + '\n', encoding='utf-8')
    if rebuilt is not None:
        rebuild_file.write_text(json.dumps(sorted(rebuilt | {SCHEDULER}), indent=2) + '\n', encoding='utf-8')


if __name__ == '__main__':
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('--game', type=Path, default=ROOT / 'private/game')
    parser.add_argument('--generated-main', type=Path, default=ROOT / 'private/handoff-camera/gen/main')
    args = parser.parse_args()
    try:
        install(args.source, args.game, args.generated_main)
    except (OSError, ValueError) as error:
        parser.error(str(error))
