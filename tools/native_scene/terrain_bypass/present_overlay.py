"""Compose terrain replay trimming with an existing private native presentation overlay."""
import argparse
import json
from pathlib import Path
import shutil
import sys

import overlay

sys.path.insert(0, str(overlay.ROOT))
from tools.native_scene.reference_capture.live_assets import catalog_fingerprint, terrain_catalog
from verify_color_shapes import audit


TYPED_HEADERS = ("live_capture.h", "live_render.h", "live_terrain_catalog.h", "native_drum_capture.h", "present_feed.h")
OPTIONAL_HEADERS = ("live_window.h", "live_player_catalog.h", "live_scene_extras.h", "native_foreground.h",
                    "native_player_capture.h", "native_player_live.h", "native_tree_capture.h", "native_tree_live.h",
                    "native_water_capture.h", "native_water_live.h", "native_house_capture.h", "native_clock_capture.h",
                    "native_grass_live.h", "grass_scene.h", "grass_observe.h", "grass_stock.h",
                    "present_device.h", "present_render.h", "present_submits.h")
RUNTIME = dict(zip(("nvn_cmd.cpp", "nvn_replay.cpp", "nvn_queue.cpp", "nvn_debug.cpp"),
                   (overlay.recording, overlay.replaying, overlay.queue, overlay.debug)))
COMPOSED = '#define NX_NATIVE_TERRAIN_PRESENT_COMPOSED\n'
TYPED_ENQUEUE = "    native_capture::live::enqueue(x24,x8,x12,x9,x1,nx::ld<uint64_t>(x29-8));"


def composed_sources(mapping, runtime, *, pin_pass_source=False):
    def source(name):
        return mapping[name].read_text(encoding="utf-8")

    presenter = source("nvn_vk.cpp")
    if ("native_presentation::prepared_frame.store(frame, std::memory_order_release)" not in presenter or
            "native_presentation::prepared_source.store(" not in presenter or
            "if (native_presentation::prepare_before_replay())" not in presenter):
        raise ValueError("The presentation overlay must prepare and publish the image with its source frame before replay")
    terrain = source("code_446.cpp")
    layer = source("code_1245.cpp")
    typed_producer = "native_capture::live::enqueue("
    typed_publication = "    native_capture::live::FramePublication native_frame(c,NXB);"
    if (typed_producer not in terrain or "native_capture::live::producer_only_requested()" not in terrain or
            "NX_COMPILED_NATIVE_PRESENT" not in terrain or "NX_COMPILED_NATIVE_PRESENT" not in layer):
        raise ValueError("The presentation overlay must retain the typed producer and publication hooks")
    pin = ", native_frame.frame_id" if pin_pass_source else ""
    layer = overlay.replace(layer, typed_publication, typed_publication +
                            f"\n    native_bypass::Pass terrain_trim(c, NXB, false{pin});")
    layer = overlay.replace(layer, "    native_capture::Pass native_pass(c,NXB);", """    std::optional<native_capture::Pass> native_pass;
    const auto capture_frame = native_capture::frame();
    if (!native_bypass::present_trim_frame(capture_frame) || native_capture::sink().range(capture_frame))
        native_pass.emplace(c, NXB);""")
    if pin_pass_source:
        terrain = overlay.replace(terrain, TYPED_ENQUEUE,
                                  '    native_capture::live::enqueue_for_trim(x24,x8,x12,x9,x1,nx::ld<uint64_t>(x29-8),uint32_t(x5),x30-NXB);')
    patched = {
        "code_446.cpp": COMPOSED + '#include "../native_bypass.h"\n' + overlay.consumer(
            terrain, capture_raw=False, inject_producer=not pin_pass_source),
        "code_1245.cpp": COMPOSED + '#include <optional>\n#include "../native_bypass.h"\n' + layer,
    }
    if mapping["nvn_vk.cpp"].with_name("live_window.h").is_file():
        presenter = overlay.replace(presenter, '#include "present_submits.h"',
                                    '#include "present_submits.h"\n#include "../present_trim.h"')
        presenter = overlay.replace(presenter, "    native_presentation::audit_submit(lists);",
                                    "    native_presentation::audit_submit(lists);\n    native_trim::SubmitStats trim_stats;")
        patched["nvn_vk.cpp"] = COMPOSED + presenter
    for name, transform in RUNTIME.items():
        original = mapping.get(name, runtime / name)
        text = original.read_text(encoding="utf-8")
        if '#include "feedback.h"' in text:
            header = original.with_name("feedback.h")
            text = overlay.replace(text, '#include "feedback.h"', f'#include "{header.as_posix()}"')
        patched[name] = COMPOSED + '#include "../native_bypass_runtime.h"\n' + transform(text)
    return patched


def witnessed_producer(text):
    signature = 'inline void enqueue(U owner, U node, U base, U index, U model, U matrix) {'
    start = text.index(signature)
    end = text.index('\n}\n', start)
    body = text[start:end]
    body = overlay.replace(body, signature,
                           'inline void enqueue_for_trim(U owner, U node, U base, U index, U model, U matrix,\n'
                           '                             uint32_t selector, U caller) {')
    body = overlay.replace(body, '        record->producers.add(frame_id, indexed, start);',
                           '        record->producers.add(frame_id, indexed, start);\n'
                           '        native_bypass::producer(owner, node, model, matrix, selector, caller, false, frame_id);')
    return text[:start] + body + text[end:]


def overlay_mapping(source, private):
    source = source.resolve()
    if not source.is_relative_to(private):
        raise ValueError("Overlay inputs must be under private/")
    mapping = {name: Path(path).resolve() for name, path in
               json.loads((source / "mapping.json").read_text(encoding="utf-8")).items()}
    if any(not path.is_relative_to(private) or path.name != name or not path.is_file()
           for name, path in mapping.items()):
        raise ValueError("The input map must refer to existing private overlay sources")
    return mapping


def covered_color_shapes(case, romfs):
    keys = ('archive', 'model', 'shape', 'index_type', 'index_count', 'index_offset', 'owned_index_digest')
    frames = audit(case, romfs, require_live=True)['frames']
    seen = [{tuple(shape[key] for key in keys) for shape in row['shapes'] if shape['in_live_catalog'] and
             shape['material'] == 'mGrass' and shape['mesh'] == 0} for row in frames]
    if len(seen[0]) != 10 or any(shapes != seen[0] for shapes in seen[1:]):
        raise ValueError("Expected the same ten certified live grass shapes across the witness frames")
    return sorted(seen[0])


def color_header(game, witness):
    romfs = game / "romfs"
    fingerprint = catalog_fingerprint(terrain_catalog(romfs)) if witness else ""
    entries = covered_color_shapes(witness, romfs) if witness else []
    items = ''.join(f'    {{{json.dumps(archive)}, {json.dumps(model)}, {kind}, {count}, {offset}, 0x{digest}ull}},\n'
                    for archive, model, _, kind, count, offset, digest in entries)
    return (f'inline constexpr std::string_view color_asset_fingerprint = "{fingerprint}";\n'
            f'inline constexpr std::array<OwnedColorShape, {len(entries)}> color_shapes{{{{\n{items}}}}};\n')


def generate(game, source, output, feedback=None, witness=None, depth_proof=False, pin_pass_source=False):
    private = overlay.ROOT / "private"
    source = source.resolve()
    output = output.resolve()
    if not source.is_relative_to(private) or not output.is_relative_to(private):
        raise ValueError("Both overlays must be under private/")
    if output.is_relative_to(source) or output.exists():
        raise ValueError("Use a new output directory outside the source presentation overlay")
    if witness is not None and not witness.resolve().is_relative_to(private):
        raise ValueError("The copied-save shape witness must remain under private/")
    overlay.verify_game(game)
    shapes = color_header(game, witness)
    mapping = overlay_mapping(source, private)
    if depth_proof:
        feed = (source / "present_feed.h").read_text(encoding="utf-8")
        presenter = mapping["nvn_vk.cpp"].read_text(encoding="utf-8")
        ready = presenter.index("prepared_frame.store(frame, std::memory_order_release)")
        if not (source / "live_window.h").is_file() or any(
                name not in feed or f"{name} = scene->" not in presenter[:ready]
                for name in ("prepared_projection", "prepared_deformation")):
            raise ValueError("The depth proof requires prepared camera and Drum data from the same source packet")
    if feedback is not None:
        if output.is_relative_to(feedback.resolve()):
            raise ValueError("Use an output directory outside the feedback overlay")
        feedback_mapping = overlay_mapping(feedback, private)
        if shared := mapping.keys() & feedback_mapping.keys():
            raise ValueError(f"Both input overlays replace {', '.join(sorted(shared))}")
        mapping.update(feedback_mapping)
    runtime = private / "handoff-camera/staged/runtime/src/nvn"
    patched = composed_sources(mapping, runtime, pin_pass_source=pin_pass_source)
    generated = output / "generated"
    overlay.support_headers(game, output, generated, source / "native_capture.h")
    (generated / "owned_color_shapes.h").write_text(shapes, encoding="utf-8")
    if depth_proof:
        (generated / "present_depth_enabled.h").write_text("#define NX_NATIVE_TERRAIN_PRESENT_DEPTH_PROOF\n", encoding="utf-8")
    for name in TYPED_HEADERS:
        if name == 'live_capture.h' and pin_pass_source:
            text = (source / name).read_text(encoding='utf-8')
            (generated / name).write_text(witnessed_producer(text), encoding='utf-8')
        else:
            shutil.copyfile(source / name, generated / name)
    for name in OPTIONAL_HEADERS:
        if (source / name).is_file():
            shutil.copyfile(source / name, generated / name)
    for name, text in patched.items():
        mapping[name] = generated / name
        mapping[name].write_text(text, encoding="utf-8")
    (output / "mapping.json").write_text(json.dumps({name: str(path) for name, path in mapping.items()}, indent=2) + "\n",
                                          encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game", type=Path, default=overlay.ROOT / "private/game")
    parser.add_argument("--presentation-overlay", type=Path, required=True)
    parser.add_argument("--feedback-overlay", type=Path, help="Optional generated feedback overlay directory")
    parser.add_argument("--color-witness", type=Path, help="Copied-save case with the exact live color geometry witness")
    parser.add_argument("--depth-proof", action="store_true", help="Include the held seven-span depth proof")
    parser.add_argument("--pin-pass-source", action="store_true", help="Keep the enrolled source through a host-frame rollover")
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    generate(args.game, args.presentation_overlay, args.output, args.feedback_overlay, args.color_witness, args.depth_proof,
             args.pin_pass_source)


if __name__ == "__main__":
    main()
