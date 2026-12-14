"""Install the evaluated home probe on a composed typed-scene producer."""

from argparse import ArgumentParser
import json
from pathlib import Path
import re

from ..reference_capture.overlay import ROOT, in_function, insert
from ..sky_capture import room_probe_illuminance_overlay as illuminance


HERE = Path(__file__).resolve().parent
PRIMARY = 'code_1245.cpp'
SCHEDULER = 'code_1257.cpp'
ILLUMINANCE = 'code_461.cpp'
OPT_IN = '#define NX_COMPILED_NATIVE_HOME_ROOM_PROBE'
CAMERA_HOOK = 'native_scene::observe_home_room_probe_camera('
LIGHT_HOOK = 'native_scene::observe_room_probe_illuminance('
INCLUDE = re.compile(r'^#include "([^"\n]+)"', re.MULTILINE)
PINS = {
    0x398F258: 0x52808208,  # Evaluated camera slot stride.
    0x398F260: 0x9B286EA2,  # Resolve the current slot's raster state.
    0x398F264: 0xAA1703E0,  # Pass the cube camera owner.
    0x398F268: 0x2A1503E1,  # Pass the evaluated camera slot.
    0x398F27C: 0x97FD7F4D,  # Original face setup call.
    0x398F280: 0x11000718,  # Advance the current cube face.
}


def verify(game):
    illuminance.verify(game)
    with (game / 'analysis/main.bin').open('rb') as source:
        for address, word in PINS.items():
            source.seek(address)
            if int.from_bytes(source.read(4), 'little') != word:
                raise ValueError(f'Unexpected home probe camera instruction at {address:#x}')


def read(path):
    return path.read_text(encoding='utf-8-sig')


def include_path(source, name):
    return (source.parent / name).resolve()


def rebased(source, text):
    def rebase(match):
        header = include_path(source, match[1])
        return f'#include "{header.as_posix()}"' if header.is_file() else match[0]
    return INCLUDE.sub(rebase, text)


def find_header(source, basename, seen):
    if source in seen or not source.is_file():
        return None
    if source.name == basename:
        return source
    seen.add(source)
    for include in INCLUDE.findall(read(source)):
        result = find_header(include_path(source, include), basename, seen)
        if result:
            return result
    return None


def camera_source(source, capture):
    text = rebased(source, read(source))
    if CAMERA_HOOK in text:
        raise ValueError('The scheduler already observes the home probe camera')
    header = HERE / 'home_room_probe_source.h'
    if not header.is_file():
        raise FileNotFoundError('Install the home probe source and publisher before generating the overlay')
    # Native capture supplies the frame ID and the guarded guest-memory reader.
    hooks = f'#include "{header.as_posix()}"'
    if not find_header(source, 'native_capture.h', set()):
        hooks = f'#include "{capture.as_posix()}"\n' + hooks
    includes = [match[0] for match in INCLUDE.finditer(text) if Path(match[1]).name == 'funcs.h']
    if len(includes) != 1:
        raise ValueError('Expected the generated scheduler to include funcs.h once')
    text = insert(text, includes[0], hooks, after=True)
    return in_function(text, '0398EAD0', lambda body: insert(body, 'x30 = NXB + 0x398f280ull;',
        '    native_scene::observe_home_room_probe_camera(native_capture::read_metadata, native_capture::frame(),\n'
        '        x23, uint32_t(x21), uint32_t(x24), x31 + 0x370, NXB);'))


def install(source, game, generated):
    source, game, generated = source.resolve(), game.resolve(), generated.resolve()
    verify(game)
    manifest = source / 'mapping.json'
    mapping = json.loads(read(manifest))
    if PRIMARY not in mapping or 'code_1241.cpp' not in mapping:
        raise ValueError('Compose the room scene producers before adding the home probe')
    primary = Path(mapping[PRIMARY]).resolve()
    primary_text = read(primary)
    if (primary_text.count('native_capture::live::FramePublication native_frame(c,NXB);') != 1 or
            '#define NX_COMPILED_NATIVE_LIVE_ROOM' not in primary_text):
        raise ValueError('The primary source must already publish evaluated rooms')
    if OPT_IN in primary_text:
        raise ValueError('The producer already has the native home probe overlay')

    publication = find_header(primary, 'live_capture.h', set())
    capture = find_header(primary, 'native_capture.h', set())
    layout = HERE / 'native_home_room_probe_layout.h'
    if not publication or 'native_room_live::publish_home_room_probe(' not in read(publication) or not layout.is_file():
        raise ValueError('Compose the home probe source and publisher before enabling the overlay')
    if not capture:
        raise ValueError('The composed scene has no shared native capture reader')

    scheduler = Path(mapping.get(SCHEDULER, generated / SCHEDULER)).resolve()
    scheduler_text = camera_source(scheduler, capture)
    light_source = Path(mapping.get(ILLUMINANCE, generated / ILLUMINANCE)).resolve()
    existing_illuminance = LIGHT_HOOK in read(light_source)
    rebuild_file = source / 'rebuild.json'
    rebuilt = set(json.loads(read(rebuild_file))) if rebuild_file.is_file() else None

    # Keep the primary beside its composed presentation headers for the exclusive compositor.
    destination = primary if primary.is_relative_to(source) else source / PRIMARY
    targets = {PRIMARY: destination, SCHEDULER: source / SCHEDULER}
    if not existing_illuminance:
        light_target = source / 'home-probe-illuminance' / ILLUMINANCE
        illuminance.generate(game, light_source, light_target)
        targets[ILLUMINANCE] = light_target
    if destination != primary:
        primary_text = rebased(primary, primary_text)
    destination.write_text(OPT_IN + '\n' + primary_text, encoding='utf-8')
    targets[SCHEDULER].write_text(scheduler_text, encoding='utf-8')
    mapping.update({name: str(path) for name, path in targets.items()})
    manifest.write_text(json.dumps(mapping, indent=2) + '\n', encoding='utf-8')
    if rebuilt is not None:
        rebuild_file.write_text(json.dumps(sorted(rebuilt | targets.keys()), indent=2) + '\n', encoding='utf-8')


if __name__ == '__main__':
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('--game', type=Path, default=ROOT / 'private/game')
    parser.add_argument('--generated-main', type=Path, default=ROOT / 'private/handoff-camera/gen/main')
    options = parser.parse_args()
    try:
        install(options.source, options.game, options.generated_main)
    except (OSError, ValueError) as error:
        parser.error(str(error))
