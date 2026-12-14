"""Add bounded static tree observations to a private 3.0.3 scene overlay."""
from argparse import ArgumentParser
import json
from pathlib import Path
import shutil

from ..house_capture.overlay import INSTRUCTIONS
from ..reference_capture.overlay import ROOT, insert, verify_inputs


HERE = Path(__file__).resolve().parent
PUBLISH = 'x30 = NXB + 0x63c20cull;'
EVALUATE = 'x30 = NXB + 0x38d6db0ull;'
FOREGROUND = 'nx_hook(c, NXB + 0x10d79e0ull)'
FOREGROUND_WORDS = (
    (0x10D79E0, 0xB9400308),  # Registered foreground pool observation.
    (0x10C81F0, 0xBD00E6C0),  # Stores the authored atlas ordinate into a newly configured slot.
    (0x10C8E04, 0x94016FDF),  # Requests the per-cell atlas ordinate.
    (0x10C8E08, 0xBD00E660),  # Stores the refreshed ordinate in the same slot.
)


def check_words(analysis, words):
    with analysis.open('rb') as stream:
        for address, expected in words:
            stream.seek(address)
            if int.from_bytes(stream.read(4), 'little') != expected:
                raise ValueError(f'unexpected tree capture instruction at {address:#x}')


def patch_publisher(text):
    text = insert(text, PUBLISH, '    { native_tree_capture::PublisherScope tree_scope(x19,x21);')
    return insert(text, PUBLISH, '    }', after=True)


def patch_evaluator(text):
    return insert(text, EVALUATE, '    native_tree_capture::static_root(x19);', after=True)


def generate(exefs, analysis, generated, overlay):
    verify_inputs(exefs, analysis)
    check_words(analysis, ((0x63C208, INSTRUCTIONS[0x63C208]), (0x38D6DAC, INSTRUCTIONS[0x38D6DAC]),
                           *FOREGROUND_WORDS))
    mapping_file = overlay / 'mapping.json'
    mapping = json.loads(mapping_file.read_text(encoding='utf-8'))
    for name, patch in (('code_136.cpp', patch_publisher), ('code_1241.cpp', patch_evaluator),
                        ('code_367.cpp', lambda text: insert(
                            text, FOREGROUND, '    native_tree_capture::foreground(x25,x31);', after=True))):
        source = Path(mapping[name]) if name in mapping else generated / name
        text = source.read_text(encoding='utf-8')
        if 'native_tree_capture.h' in text:
            raise ValueError(f'tree overlay is already installed in {source}')
        output = overlay / name
        output.write_text('#include "native_tree_capture.h"\n' + patch(text), encoding='utf-8')
        mapping[name] = str(output)
    shutil.copyfile(HERE / 'native_tree_capture.h', overlay / 'native_tree_capture.h')
    shutil.copyfile(HERE / 'native_foreground.h', overlay / 'native_foreground.h')
    mapping_file.write_text(json.dumps(mapping, indent=2), encoding='utf-8')


def generate_live(exefs, analysis, generated, overlay):
    verify_inputs(exefs, analysis)
    check_words(analysis, FOREGROUND_WORDS)
    if not (overlay / 'live_render.h').is_file():
        raise ValueError('live foreground overlay requires the live scene headers')
    mapping_file = overlay / 'mapping.json'
    mapping = json.loads(mapping_file.read_text(encoding='utf-8'))
    name = 'code_367.cpp'
    source = Path(mapping[name]) if name in mapping else generated / name
    text = source.read_text(encoding='utf-8')
    if 'native_tree_live.h' in text:
        raise ValueError('live foreground overlay is already installed')
    text = insert(text, FOREGROUND, '    native_tree_live::observe(x25,x31);', after=True)
    destination = overlay / name
    destination.write_text('#include "native_tree_live.h"\n' + text, encoding='utf-8')
    mapping[name] = str(destination)
    for header in ('native_tree_live.h', 'native_foreground.h'):
        shutil.copyfile(HERE / header, overlay / header)
    mapping_file.write_text(json.dumps(mapping, indent=2), encoding='utf-8')


def generate_foreground(exefs, analysis, generated, overlay, catalog):
    verify_inputs(exefs, analysis)
    check_words(analysis, FOREGROUND_WORDS[:1])
    mapping_file = overlay / 'mapping.json'
    mapping = json.loads(mapping_file.read_text(encoding='utf-8'))
    name = 'code_367.cpp'
    source = Path(mapping.get(name, generated / name))
    text = insert(source.read_text(encoding='utf-8'), FOREGROUND,
                  '    native_foreground_live::observe(x25,x31);', after=True)
    destination = overlay / name
    destination.write_text('#include "native_foreground_live.h"\n' + text, encoding='utf-8')
    mapping[name] = str(destination)
    for header in ('native_foreground_live.h', 'native_foreground.h'):
        shutil.copyfile(HERE / header, overlay / header)
    shutil.copyfile(catalog, overlay / 'live_foreground_catalog.h')
    mapping_file.write_text(json.dumps(mapping, indent=2), encoding='utf-8')


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--exefs-main', required=True, type=Path)
    parser.add_argument('--analysis-main', required=True, type=Path)
    parser.add_argument('--generated-main', required=True, type=Path)
    parser.add_argument('--terrain-overlay', required=True, type=Path)
    parser.add_argument('--live', action='store_true', help='Install the raw-free mature oak observer')
    args = parser.parse_args()
    output = args.terrain_overlay.resolve()
    if not output.is_relative_to(ROOT / 'private'):
        parser.error('tree capture requires a private terrain overlay')
    try:
        install = generate_live if args.live else generate
        install(args.exefs_main, args.analysis_main, args.generated_main, output)
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
