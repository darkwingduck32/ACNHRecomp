"""Install live reaction particles on a composed native scene player."""
from argparse import ArgumentParser
import json
from pathlib import Path
import re

from .reference_capture.overlay import ROOT, insert, verify_inputs
from .terminal_cut.overlay import rebase_includes
from .tree_capture.overlay import check_words


def install(source, game, generated):
    source = source.resolve()
    if not source.is_relative_to(ROOT / 'private'):
        raise ValueError('use a private exclusive player overlay')
    analysis = game / 'analysis/main.bin'
    verify_inputs(game / 'exefs/main', analysis)
    check_words(analysis, ((0x23db74, 0x97ff8f2f), (0x23db78, 0xb9418e68)))
    mapping_path = source / 'mapping.json'
    rebuild_path = source / 'rebuild.json'
    mapping = json.loads(mapping_path.read_text(encoding='utf-8'))
    rebuild = set(json.loads(rebuild_path.read_text(encoding='utf-8')))
    publisher_units = {}
    for unit, path in mapping.items():
        if unit not in rebuild or not unit.startswith('code_'):
            continue
        text = Path(path).read_text(encoding='utf-8')
        if publisher := re.search(r'^#include "([^"\n]*/live_capture\.h)"', text, re.M):
            publisher_units[unit] = Path(publisher[1])
    if not publisher_units or any(not path.resolve().is_relative_to(ROOT / 'private')
                                  for path in publisher_units.values()):
        raise ValueError('expected private copies of the composed scene publisher')
    header = Path(__file__).with_name('reaction_particles_source.h').as_posix()
    for publisher in set(publisher_units.values()):
        text = publisher.read_text(encoding='utf-8')
        include = f'#include "{header}"'
        if include not in text:
            text = insert(text, '#pragma once', '#define NX_COMPILED_NATIVE_REACTION_PARTICLES 1\n' + include, after=True)
        call = '        native_reaction_particles::append(frame_id, camera, instances, NATIVE_SCENE_LIVE_MAX_INSTANCES);'
        previous = '        native_reaction_particles::append(frame_id, instances, NATIVE_SCENE_LIVE_MAX_INSTANCES);'
        text = text.replace(previous, call)
        append_particles = call + '\n        if (!palette_offsets.empty()) palette_offsets.resize(instances.size(), UINT32_MAX);'
        room = text.find('    void publish_room() {')
        terrain = text.index('    void seal(')
        if room != -1 and call not in text[room:terrain]:
            text = insert(text, '        const auto player_instances = instances.size() - room_instances;',
                          append_particles, after=True)
        if call not in text[text.index('    void seal('):]:
            text = insert(text, '        if (!foliage_v.empty()) foliage_v.resize(instances.size(), NATIVE_SCENE_LIVE_NO_FOLIAGE);',
                          append_particles)
        publisher.write_text(text, encoding='utf-8')

    name = 'code_048.cpp'
    original = Path(mapping.get(name, generated / name))
    text = rebase_includes(original.read_text(encoding='utf-8'), original.parent)
    call = '    native_reaction_particles::observe(x19);'
    if call not in text:
        marker = ' // bl #0x221830\n'
        if text.count(marker) != 1:
            raise ValueError('expected the completed emitter-set calculation')
        text = text.replace(marker, marker + call + '\n')
        text = f'#include "{header}"\n' + text
    target = source / name
    target.write_text(text, encoding='utf-8')
    mapping[name] = target.as_posix()
    rebuild.add(name)
    mapping_path.write_text(json.dumps(mapping, indent=2) + '\n', encoding='utf-8')
    rebuild_path.write_text(json.dumps(sorted(rebuild), indent=2) + '\n', encoding='utf-8')
    for unit in publisher_units:
        Path(mapping[unit]).touch()


if __name__ == '__main__':
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('--game', type=Path, default=ROOT / 'private/game')
    parser.add_argument('--generated', type=Path, default=ROOT / 'private/handoff-camera/gen/main')
    args = parser.parse_args()
    install(args.source, args.game.resolve(), args.generated.resolve())
