"""Install live furniture discovery in a composed Windows game source."""
from argparse import ArgumentParser
import json
import re
from pathlib import Path

from ..terminal_cut.overlay import rebase_includes
from ..reference_capture.overlay import in_function, insert

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]


def install(source, *, filesystem=ROOT / 'runtime/src/hle_fs.cpp', generated=ROOT / 'private/handoff-camera/gen/main'):
    if not source.resolve().is_relative_to(ROOT / 'private'):
        raise ValueError('use a private exclusive player overlay')
    source = source.resolve()
    header = (HERE / 'furniture_source.h').as_posix()
    bindings = (HERE / 'furniture_bindings.h').as_posix()
    models = (HERE / 'native_models.h').as_posix()
    design = (HERE.parent / 'player_capture/design_source.h').as_posix()
    mappings = source / 'mapping.json'
    rebuild_file = source / 'rebuild.json'
    mapping = json.loads(mappings.read_text(encoding='utf-8'))
    rebuild = set(json.loads(rebuild_file.read_text(encoding='utf-8')))
    evaluator_file = Path(mapping['code_1241.cpp'])
    evaluator = evaluator_file.read_text(encoding='utf-8')
    evaluator_headers = re.findall(r'#include "([^"\n]*native_room_live\.h)"', evaluator)
    room_headers = sorted(set(source.glob('*/native_room_live.h')) | {Path(header) for header in evaluator_headers})
    if not room_headers:
        raise ValueError('the exclusive player needs a composed room source')
    for room in room_headers:
        if not room.resolve().is_relative_to(ROOT / 'private'):
            raise ValueError('expected a private copy of the evaluator header')
        text = room.read_text(encoding='utf-8')
        if '#define NX_LIVE_FURNITURE' not in text:
            text = insert(text, '#include "native_capture.h"', f'#include "{bindings}"', after=True)
            text = '#define NX_LIVE_FURNITURE 1\n' + text
        if f'#include "{design}"' not in text:
            text = insert(text, '#include "native_capture.h"', f'#include "{design}"', after=True)
        room.write_text(text, encoding='utf-8')
    player_headers = re.findall(r'#include "([^"\n]*native_player_live\.h)"', evaluator)
    adapters = set(source.glob('*/native_player_live.h')) | {Path(path) for path in player_headers}
    for player in sorted(adapters):
        if not player.resolve().is_relative_to(ROOT / 'private'):
            raise ValueError('expected a private copy of the player header')
        text = player.read_text(encoding='utf-8')
        if '#define NX_LIVE_EQUIPMENT_ASSETS' not in text:
            text = '#define NX_LIVE_EQUIPMENT_ASSETS 1\n' + text
        dependencies = [f'#include "{path}"' for path in (bindings, models, design) if f'#include "{path}"' not in text]
        if dependencies:
            text = insert(text, '#include "native_player_capture.h"', '\n'.join(dependencies), after=True)
        player.write_text(text, encoding='utf-8')
    owner_context = ''
    owner_component = Path(mapping['code_136.cpp']).read_text(encoding='utf-8')
    if 'native_room_live::PublisherScope' in owner_component:
        owner_context = 'native_room_live::publisher.component, native_room_live::publisher.assembly'
    elif 'native_tree_capture::static_root' in evaluator:
        owner_context = 'native_tree_capture::publisher.component, native_tree_capture::publisher.root'
    if player_headers and owner_context:
        if 'native_player_live::field_attachment' not in evaluator:
            marker = 'native_room_live::observe(x19);'
            if evaluator.count(marker) != 1:
                raise ValueError('could not identify the composed attachment evaluator')
            evaluator = evaluator.replace(marker, f'native_room_live::observe(x19, {owner_context}, NXB,\n'
                                          '                              native_player_live::field_attachment,\n'
                                          '                              native_player_live::evaluated_scene_heap);')
        evaluator = evaluator.replace('native_player_live::observe_equipment(x19,NXB);',
                                      f'native_player_live::observe_equipment(x19,NXB,{owner_context});')
        evaluator_file.write_text(evaluator, encoding='utf-8')
    target = source / 'hle_fs.cpp'
    base = Path(mapping.get('hle_fs.cpp', filesystem))
    text = rebase_includes(base.read_text(encoding='utf-8'), base.parent)
    archive_hook = 'native_furniture_source::opened_archive(guest, uint32_t(nx::g_frame.load(std::memory_order_relaxed)));'
    if 'native_furniture_source::opened_archive' not in text:
        start = text.index('void OpenFile(CPU& c)')
        end = text.index('std::shared_ptr<File> open_file', start)
        body = text[start:end]
        marker = 'note_open("OpenFile", guest, "ok");'
        if body.count(marker) != 2:
            raise ValueError('could not identify both successful archive opens')
        lines = body.splitlines(keepends=True)
        parts = []
        for line in lines:
            parts.append(line)
            if marker in line:
                indent = line[:len(line) - len(line.lstrip())]
                parts.append(indent + 'if (!(mode & 2)) ' + archive_hook + '\n')
        text = f'#include "{header}"\n' + text[:start] + ''.join(parts) + text[end:]
    else:
        text = text.replace('native_furniture_source::opened_archive(guest);', archive_hook)
    target.write_text(text, encoding='utf-8')
    mapping['hle_fs.cpp'] = str(target)
    rebuild.add('hle_fs.cpp')
    bind_source = Path(mapping['code_467.cpp'])
    bind_code = bind_source.read_text(encoding='utf-8')
    if 'native_furniture_source::observe_texture' not in bind_code:
        includes = [line for line in bind_code.splitlines() if 'native_face_binding_probe.h"' in line]
        if len(includes) != 1:
            raise ValueError('expected the resident material binding hook')
        bind_code = insert(bind_code, includes[0], f'#include "{bindings}"', after=True)
        bind_code = in_function(bind_code, '01564990', lambda body: insert(
            body, '// str x8, [x12, x28]',
            '    native_furniture_source::observe_texture(x22, x0, uint32_t(x23));', after=True))
        bind_source.write_text(bind_code, encoding='utf-8')
    rebuild.update(('code_467.cpp', 'code_1241.cpp'))

    def install_design_hook(unit, address, observer, transform):
        base = Path(mapping.get(unit, generated / unit))
        code = rebase_includes(base.read_text(encoding='utf-8-sig'), base.parent)
        if observer not in code:
            code = f'#include "{design}"\n' + in_function(code, address, transform)
        target = source / unit
        target.write_text(code, encoding='utf-8')
        mapping[unit] = str(target)
        rebuild.add(unit)

    if adapters:
        def checkout(body):
            for label in ('L_1496788:;', 'L_1496874:;'):
                body = insert(body, label,
                              '    native_design_source::observe_completed(x21, nx::ld<uint64_t>(x21 + 0x4048));',
                              after=True)
            return body

        install_design_hook('code_449.cpp', '01496728', 'native_design_source::observe_completed', checkout)
    install_design_hook('code_450.cpp', '014A2270', 'native_design_source::observe_scaled', lambda body: insert(
        body, '// bl #0x14a4250', '    native_design_source::observe_scaled(x20, x19);', after=True))
    install_design_hook('code_450.cpp', '014A1D30', 'native_design_source::observe_ground_pixels', lambda body: insert(
        body, 'L_14A2180:;', '    native_design_source::observe_ground_pixels(x22);', after=True))
    mappings.write_text(json.dumps(mapping, indent=2)+'\n', encoding='utf-8')
    rebuild_file.write_text(json.dumps(sorted(rebuild), indent=2)+'\n', encoding='utf-8')


if __name__ == '__main__':
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('--generated', type=Path, default=ROOT / 'private/handoff-camera/gen/main')
    args = parser.parse_args()
    install(args.source, generated=args.generated)
