"""Add a fail-closed terminal Vulkan issue guard to the private closed-window observer."""
from argparse import ArgumentParser
import json
from pathlib import Path
import re

from . import overlay as terminal

PUBLISH = '        const bool sent = publisher->publish(frame, digest);'
ACQUIRE = '    if (c.x[2]) st<int32_t>(c.x[2], index);'
STOCK_ISSUE = 'if (emit) p_vkCmdDrawIndexed(cb, count, uint32_t(std::max(1, c.i[3])), 0, c.i[1], uint32_t(c.i[2]));'


def include(name):
    return f'#include "{(terminal.HERE / name).as_posix()}"'


def patch_publisher(value):
    value = terminal.insert(value, '#pragma once', include('headless_cut_guard.h'), after=True)
    return terminal.insert(value, PUBLISH, '        if (sent) terminal_headless_cut::note_sent(frame.id, digest);',
                           after=True)


def patch_draw(value):
    value = terminal.insert(value, 'void draw_issue(VkCommandBuffer cb,', include('headless_cut_issue.inc') + '\n')
    if value.count(STOCK_ISSUE) != 1:
        raise ValueError('unexpected original indexed draw')
    return value.replace(STOCK_ISSUE, STOCK_ISSUE.replace('if (emit)',
                         'if (emit && !terminal_cut_issue(t, c, vs, fs, vp, sc))'))


def include_window(value):
    marker = next((line for line in value.splitlines() if line.endswith('/terminal_witness.h"')), None)
    if not marker:
        raise ValueError('missing pinned terminal witness include')
    return terminal.insert(value, marker, include('headless_cut_window.h'), after=True)


def patch_queue(value):
    value = terminal.insert(value, ACQUIRE, '    terminal_headless_cut::note_acquire(c, w, index);')
    return include_window(value)


def patch_debug(value):
    value = terminal.insert(value, '#include "platform.h"', include('headless_cut_guard.h'), after=True)
    return terminal.insert(value, '            log("snap_draws: %zu draws from draw %llu", live.size(),',
                           '            terminal_headless_cut::note_live_snapshot();')


def includes_source(path, parent, sought, visited):
    if path in visited or not path.is_file():
        return False
    if path == sought:
        return True
    visited.add(path)
    text = path.read_text(encoding='utf-8')
    includes = re.findall(r'^\s*#\s*include\s+"([^"]+)"', text, flags=re.MULTILINE)
    for name in includes:
        include_path = (path.parent / name).resolve()
        if include_path.is_relative_to(parent) and includes_source(include_path, parent, sought, visited):
            return True
    return False


def generate(observer, presentation, runtime, output):
    private = terminal.PRIVATE
    if not output.is_relative_to(private) or output == private or output.exists():
        raise ValueError('choose a new directory under private/')
    # The preceding observer verifies guest/runtime pins. Reject an unrelated generated mapping.
    mapping = json.loads((observer / 'mapping.json').read_text(encoding='utf-8'))
    paths = {name: Path(source).resolve() for name, source in mapping.items()}
    for name in ('nvn_draw.cpp', 'nvn_queue.cpp', 'nvn_vk.cpp', 'nvn_objects.cpp'):
        if not paths[name].is_relative_to(observer):
            raise ValueError(f'{name} needs the composed read-only witness')
    if paths['nvn_vk.cpp'].parent != observer / 'terminal':
        raise ValueError('expected the headless present witness')
    for name in mapping:
        if name.startswith('code_') and paths[name].parent != presentation:
            raise ValueError('observer and source publisher use different composition')

    cloned = output / 'scene'
    cloned.mkdir(parents=True)
    publisher = presentation / 'present_channel.h'
    for file in presentation.iterdir():
        if file.is_file() and file.name != 'mapping.json':
            value = file.read_bytes().replace(presentation.as_posix().encode(), cloned.as_posix().encode())
            if file == publisher:
                value = patch_publisher(value.decode('utf-8')).encode('utf-8')
            (cloned / file.name).write_bytes(value)
    changed = set()
    for name, source in paths.items():
        if includes_source(source, presentation, publisher, set()):
            changed.add(name)
            if source.is_relative_to(presentation):
                paths[name] = cloned / source.name
            else:
                value = terminal.rebase_includes(source.read_text(encoding='utf-8'), source.parent)
                value = value.replace(presentation.as_posix(), cloned.as_posix())
                paths[name] = output / name
                paths[name].write_text(value, encoding='utf-8')
    if 'code_1245.cpp' not in changed:
        raise ValueError('the typed producer did not reach the exact publisher')
    transforms = {'nvn_draw.cpp': lambda value: include_window(patch_draw(value)),
                  'nvn_queue.cpp': patch_queue, 'nvn_debug.cpp': patch_debug}
    for name, transform in transforms.items():
        source = paths.get(name, runtime / 'nvn' / name)
        target = output / name
        target.write_text(transform(source.read_text(encoding='utf-8')), encoding='utf-8')
        paths[name] = target
        changed.add(name)
    (output / 'mapping.json').write_text(json.dumps({x: str(y) for x, y in paths.items()}, indent=2) + '\n',
                                         encoding='utf-8')
    (output / 'rebuild.json').write_text(json.dumps(sorted(changed), indent=2) + '\n', encoding='utf-8')


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--observer', type=Path, required=True)
    parser.add_argument('--presentation-overlay', type=Path, required=True)
    parser.add_argument('--runtime', type=Path, default=terminal.PRIVATE / 'handoff-camera/staged/runtime/src')
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    try:
        generate(args.observer.resolve(), args.presentation_overlay.resolve(), args.runtime.resolve(), args.output.resolve())
    except (KeyError, OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
