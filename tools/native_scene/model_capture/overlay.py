"""Observe authored model names and world roots at the shared G3D evaluator."""
from argparse import ArgumentParser
import json
from pathlib import Path
import shutil

from ..house_capture.overlay import INSTRUCTIONS
from ..reference_capture.overlay import insert, verify_inputs
from ..tree_capture.overlay import EVALUATE, PUBLISH, check_words
from ..terminal_cut.overlay import rebase_includes


def generate(exefs, analysis, source, output):
    verify_inputs(exefs, analysis)
    check_words(analysis, ((0x38D6DAC, INSTRUCTIONS[0x38D6DAC]),))
    header = Path(__file__).with_name('native_models.h').as_posix()
    text = rebase_includes(source.read_text(encoding='utf-8'), source.parent)
    if 'native_tree_capture.h"' not in text:
        raise ValueError('use the composed model evaluator with the native capture sink')
    text = insert(text, 'native_tree_capture.h"', f'#include "{header}"', after=True)
    text = insert(text, EVALUATE, '    native_models::observe(x19);', after=True)
    if output.exists():
        raise ValueError('choose a new model observation source')
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(text, encoding='utf-8')


def generate_live(exefs, analysis, overlay, catalog):
    verify_inputs(exefs, analysis)
    sites = (0x63C208, 0x38D6DAC)
    check_words(analysis, tuple((site, INSTRUCTIONS[site]) for site in sites))
    mapping_file = overlay / 'mapping.json'
    mapping = json.loads(mapping_file.read_text(encoding='utf-8'))
    source = Path(mapping['code_1241.cpp'])
    text = insert(source.read_text(encoding='utf-8'), EVALUATE, '    native_room_live::observe(x19);', after=True)
    source.write_text('#include "native_room_live.h"\n' + text, encoding='utf-8')
    publisher = Path(mapping['code_136.cpp'])
    text = insert(publisher.read_text(encoding='utf-8'), PUBLISH,
                  '    { native_room_live::PublisherScope room_scope(x19,x21);')
    text = insert(text, PUBLISH, '    }', after=True)
    publisher.write_text('#include "native_room_live.h"\n' + text, encoding='utf-8')
    for name in ('native_models.h', 'native_room_live.h'):
        shutil.copyfile(Path(__file__).with_name(name), overlay / name)
    for name in ('room_probe_source.h', 'animated_texture_source.h', 'greenhouse_room_probe_scene_source.h',
                 'native_room_probe_visibility.h', 'greenhouse_probe_retention.h'):
        header = Path(__file__).with_name(name)
        (overlay / name).write_text(f'#include "{header.as_posix()}"\n', encoding='ascii')
    shutil.copyfile(Path(__file__).parents[1] / 'texture_srt.h', overlay / 'texture_srt.h')
    motion = Path(__file__).parents[1] / 'surface_emission_motion.h'
    (overlay / motion.name).write_text(f'#include "{motion.as_posix()}"\n', encoding='ascii')
    clouds = Path(__file__).parents[1] / 'sky_capture/park_clouds.h'
    (overlay / clouds.name).write_text(f'#include "{clouds.as_posix()}"\n', encoding='ascii')
    moon = Path(__file__).parents[1] / 'sky_capture/vr_moon.h'
    (overlay / moon.name).write_text(f'#include "{moon.as_posix()}"\n', encoding='ascii')
    shutil.copyfile(catalog, overlay / 'live_room_catalog.h')


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--exefs-main', required=True, type=Path)
    parser.add_argument('--analysis-main', required=True, type=Path)
    parser.add_argument('--source', required=True, type=Path)
    parser.add_argument('--output', required=True, type=Path)
    args = parser.parse_args()
    try:
        generate(args.exefs_main, args.analysis_main, args.source.resolve(), args.output.resolve())
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
