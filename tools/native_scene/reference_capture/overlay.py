"""Generate the private ACNH 3.0.3 pre-encoding scene capture overlay."""
import argparse
import json
from pathlib import Path
import re
import shutil


HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
BUILD_ID = bytes.fromhex("FF1D1C05670DB6021C85B624A710B963")
INSTRUCTIONS = {
    0x146AC2C: 0xF90007E8,
    0x146B1D4: 0x34000068,
    0x146B1DC: 0x34FFFD28,
    0x39052E0: 0xD103C3FF,
    0x1571A70: 0x3DDB6F04,
}
WORKER_INSTRUCTIONS = {
    0x3A0160C: 0x97FC2DE1,
    0x3A017D8: 0x97FC2E0E,
    0x3A017E0: 0x97FC2EB4,
    0x386D3B4: 0xD63F0100,
}
LIVE_INSTRUCTIONS = {
    0x7A882C: 0xD63F0100,  # Bent outdoor view.
    0x1468B04: 0xA900250A,  # Copies the field wave tuple into the outdoor graphics scene.
    0x146A724: 0xF9403D09,  # Scene's Drum manager slot.
    0x146ABB4: 0x9115600B,  # Manager's next enqueue index address.
    0x146ABC0: 0x885F7D68,  # Exclusive load of the next enqueue index.
    0x146ABC4: 0x1100050C,  # Increment the index.
    0x146ABC8: 0x880D7D6C,  # Exclusive store of the incremented index.
    0x146ABCC: 0x35FFFFAD,  # Retry a failed index allocation.
    0x146ABD4: 0xF9428F0C,  # Node array base in x12.
    0x146ABE8: 0xB9451309,  # Manager capacity.
    0x146ABF0: 0x6B08013F,
    0x146ABF4: 0x9A9F8149,  # Bounded node index in x9.
    0x146ABFC: 0x52800708,  # Node stride.
    0x146AC08: 0x9B083128,  # Node address in x8.
    0x146B18C: 0x8B090113,  # Selector's next node address in x19.
    0x374B940: 0xD63F0100,
    0x37E4634: 0x2D470801,
    0x37E5678: 0xD63F0100,  # Refreshes the same field projection when it is stale.
    0x37E5968: 0xBD409800,
    0x386D42C: 0xD63F0100,
    0x3883AAC: 0xD63F0100,
}


def verify_inputs(exefs, analysis, *, worker_timeline=False, live_base_ground=False):
    with exefs.open("rb") as stream:
        header = stream.read(0x60)
    if header[:4] != b"NSO0" or header[0x40:0x50] != BUILD_ID:
        raise ValueError("The capture overlay requires the supported ACNH 3.0.3 main build ID")
    with analysis.open("rb") as stream:
        instructions = dict(INSTRUCTIONS)
        if worker_timeline:
            instructions.update(WORKER_INSTRUCTIONS)
        if live_base_ground:
            instructions.update(LIVE_INSTRUCTIONS)
        for address, expected in instructions.items():
            stream.seek(address)
            if int.from_bytes(stream.read(4), "little") != expected:
                raise ValueError(f"Unexpected main instruction at {address:#x}")


def insert(text, marker, statement, *, after=False):
    matches = [line for line in text.splitlines() if marker in line]
    if len(matches) != 1:
        raise ValueError(f"Expected one generated marker {marker!r}, got {len(matches)}")
    original = matches[0]
    replacement = f"{original}\n{statement}" if after else f"{statement}\n{original}"
    return text.replace(original, replacement, 1)


def in_function(text, address, transform):
    start = text.index(f"void main_{address}(nx::CPU& NX_RESTRICT c) {{")
    end = text.index("\n}", start)
    return text[:start] + transform(text[start:end]) + text[end:]


def terrain(text, *, worker_timeline=False, live_base_ground=False):
    thread_flag = ",true" if worker_timeline else ""
    enqueue = f"    native_capture::enqueue(x24,x8,x1,nx::ld<uint64_t>(x29-8),uint32_t(x5),x30-NXB{thread_flag});"
    accepted = (
        "    native_capture::accepted(nx::ld<uint64_t>(x29-0x10),x19,0x146b1e0, "
        f"uint32_t(nx::ld<uint64_t>(x29-0x18)),x20,0,x30-NXB{thread_flag});"
    )
    if live_base_ground:
        enqueue += "\n    native_capture::live::enqueue(x24,x8,x12,x9,x1,nx::ld<uint64_t>(x29-8));"
        accepted += ("\n    if (!native_capture::live::producer_only_requested()) "
                     "native_capture::live::accepted(nx::ld<uint64_t>(x29-0x10),x19,"
                     "uint32_t(nx::ld<uint64_t>(x29-0x18)));")
    text = in_function(text, "0146AB80", lambda body: insert(body, "nx_hook(c, NXB + 0x146ac2cull)", enqueue))
    return insert(text, "L_146B1E0:;", accepted, after=True)


def matrix(address, probe, *, live_base_ground=False):
    statement = f"    native_capture::{probe}(x0,x1,c.x[30]-NXB);"
    if live_base_ground:
        statement += f"\n    native_capture::live::{probe}(x0,x1,c.x[30]-NXB);"
    return lambda text: in_function(text, address, lambda body: insert(
        body, "// ret ", statement))


TRANSFORMS = {
    "code_446.cpp": terrain,
    "code_1220.cpp": matrix("037E4634", "look"),
    "code_1221.cpp": matrix("037E5968", "project"),
    "code_1245.cpp": lambda text: insert(
        text, "void main_039052E0(nx::CPU& NX_RESTRICT c) {", "    native_capture::Pass native_pass(c,NXB);",
        after=True),
    "code_468.cpp": lambda text: insert(
        text, "nx_hook(c, NXB + 0x1571a70ull)", "    native_capture::context(x24,x30-NXB);"),
}


def scheduler(text):
    text = insert(text, 'x30 = NXB + 0x3a01610ull',
                  '    native_capture::worker_event(0,x0,x19,x2,x1,0x3a0160c);')
    text = insert(text, 'x30 = NXB + 0x3a017dcull',
                  '    native_capture::worker_event(1,x20,x19,0,0,0x3a017d8);')
    return insert(text, 'x30 = NXB + 0x3a017e4ull',
                  '    native_capture::worker_event(2,x20,x19,0,0,0x3a017e0);', after=True)


def after_layer_setup(text):
    return insert(text, 'x30 = NXB + 0x386d3b8ull',
                  '    native_capture::worker_event(3,0,x19,0,0,0x386d3b4);', after=True)


def live_pass(text):
    text = TRANSFORMS['code_1245.cpp'](text)
    return insert(text, '    native_capture::Pass native_pass(c,NXB);',
                  '    native_capture::live::FramePublication native_frame(c,NXB);', after=True)


def bind_presentation_headers(output):
    # Share paths for the portable types reached by both the frame stream and the game hooks.
    for name in ('outdoor_lighting.h', 'frame_stream.h'):
        header = HERE.parent / name
        copy = output / name
        if not copy.is_file() or copy.read_bytes() != header.read_bytes():
            continue
        if name == 'outdoor_lighting.h':
            copy.write_text(f'#include "{header.as_posix()}"\n', encoding='ascii')
            continue

        def bind(match):
            source = header.parent / match[1]
            return f'#include "{source.as_posix()}"' if source.is_file() else match[0]

        text = re.sub(r'^#include "([^"\n]+)"', bind, header.read_text(encoding='utf-8'), flags=re.MULTILINE)
        copy.write_text(text, encoding='utf-8')


def generate(exefs, analysis, generated, output, *, worker_timeline=False, live_base_ground=False,
             live_terrain_romfs=None, live_river_bed=False, live_terrain_albedo=False, live_field_grass=False,
             live_waterfalls=False):
    live_base_ground = live_base_ground or live_terrain_romfs is not None
    verify_inputs(exefs, analysis, worker_timeline=worker_timeline, live_base_ground=live_base_ground)
    transforms = TRANSFORMS
    if worker_timeline:
        transforms = {**TRANSFORMS, 'code_1267.cpp': scheduler, 'code_1232.cpp': after_layer_setup}
    if worker_timeline or live_base_ground:
        transforms = {**transforms, 'code_446.cpp': lambda text:
                      terrain(text, worker_timeline=worker_timeline, live_base_ground=live_base_ground)}
    live_units = {}
    if live_base_ground:
        live_units = {'code_446.cpp': transforms['code_446.cpp'],
                      'code_1220.cpp': matrix("037E4634", "look", live_base_ground=True),
                      'code_1221.cpp': matrix("037E5968", "project", live_base_ground=True),
                      'code_1245.cpp': live_pass}
        transforms = {**transforms, **live_units}
    sources = {name: transform((generated / name).read_text(encoding="utf-8"))
               for name, transform in transforms.items()}
    output.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(HERE / "native_capture.h", output / "native_capture.h")
    if live_base_ground:
        capture = (HERE / 'live_capture.h').read_text(encoding='utf-8')
        shared_include = f'#include "{HERE.parent.as_posix()}/'
        (output / 'live_capture.h').write_text(
            capture.replace('#include "../', shared_include), encoding='utf-8')
        shutil.copyfile(HERE / 'live_window.h', output / 'live_window.h')
        layout_header = (HERE / 'streamed_minimap.h').read_text(encoding='utf-8')
        layout_channel = (HERE.parent / 'island_layout_channel.h').as_posix()
        (output / 'streamed_minimap.h').write_text(
            layout_header.replace('../island_layout_channel.h', layout_channel), encoding='utf-8')
        shutil.copyfile(HERE / 'native_drum_capture.h', output / 'native_drum_capture.h')
        shutil.copyfile(HERE.parent / 'live_probe/live_render.h', output / 'live_render.h')
        outdoor = HERE.parent / 'outdoor_lighting.h'
        (output / outdoor.name).write_text(f'#include "{outdoor.as_posix()}"\n', encoding='ascii')
        for name, target in (('sky_parameters.h', 'sky_parameters.h'),
                             ('park_clouds.h', 'sky_capture/park_clouds.h'),
                             ('vr_moon.h', 'sky_capture/vr_moon.h'),
                             ('native_scene_tone_source.h', 'sky_capture/native_scene_tone_source.h'),
                             ('surface_emission_motion.h', 'surface_emission_motion.h'),
                             ('home_room_probe_scene.h', 'home_room_probe_scene.h'),
                             ('native_house_entrance.h', 'house_capture/native_house_entrance.h'),
                             ('native_sky_source.h', 'sky_capture/native_sky_source.h')):
            header = (HERE.parent / target).as_posix()
            (output / name).write_text(f'#include "{header}"\n', encoding='ascii')
    if live_terrain_romfs is not None:
        from .live_assets import cpp_catalog, terrain_catalog
        catalog = terrain_catalog(live_terrain_romfs, river_bed=live_river_bed, field_grass=live_field_grass,
                                  waterfalls=live_waterfalls)
        (output / 'live_terrain_catalog.h').write_text(cpp_catalog(catalog, terrain_albedo=live_terrain_albedo), encoding='utf-8')
    mapping = {}
    for name, text in sources.items():
        destination = output / name
        header = 'live_capture.h' if name in live_units else 'native_capture.h'
        define = '#define NX_COMPILED_LIVE_TERRAIN_CATALOG\n' if name in live_units and live_terrain_romfs else ''
        destination.write_text(define + f'#include "{header}"\n' + text, encoding="utf-8")
        mapping[name] = str(destination)
    (output / "mapping.json").write_text(json.dumps(mapping, indent=2), encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exefs-main", required=True, type=Path)
    parser.add_argument("--analysis-main", required=True, type=Path)
    parser.add_argument("--generated-main", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--worker-timeline", action="store_true")
    parser.add_argument("--live-base-ground", action="store_true")
    parser.add_argument('--live-terrain-romfs', type=Path, help='Compile the opaque terrain catalog from local assets')
    args = parser.parse_args()
    output = args.output.resolve()
    if not output.is_relative_to(ROOT / "private") or output == args.generated_main.resolve():
        parser.error("The overlay output must be a separate directory under private/")
    try:
        generate(args.exefs_main, args.analysis_main, args.generated_main, output,
                 worker_timeline=args.worker_timeline, live_base_ground=args.live_base_ground,
                 live_terrain_romfs=args.live_terrain_romfs)
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
