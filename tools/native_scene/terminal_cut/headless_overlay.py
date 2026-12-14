"""Compose read-only headless terminal and feedback observers over an external-channel player."""
from argparse import ArgumentParser
import json
from pathlib import Path

from ..feedback import overlay as feedback
from . import overlay as terminal


def image_copy_source(text):
    return terminal.insert(text, '    if (!src || !dst) return;', '''
    if (native_feedback::enabled()) {
        const auto* object = get<Texture>(c.a[0]);
        const auto* pool = object ? pool_at_gpu(object->gpu, nullptr) : nullptr;
        native_feedback::event("terminal_copy_source", 0, c.a[0], uint64_t(src->image),
                               object ? object->gpu : 0, object ? object->storage_size : 0,
                               pool ? pool->gpu : 0, c.a[1]);
    }''', after=True)


def sampled_storage(text):
    marker = '        if (native_feedback::active_sample->compute) {'
    if text.count(marker) != 1:
        raise ValueError('expected one sampled texture storage observer')
    text = text.replace(marker, '        {', 1)
    text = terminal.insert(text, '                native_feedback::event("texture_storage", 0, texture, image,', '''
                using StorageKey = std::array<uint64_t, 5>;
                const StorageKey storage{
                    texture, image, object->gpu, object->storage_size, pool ? pool->gpu : 0};
                static thread_local uint64_t frame = UINT64_MAX;
                static thread_local std::set<StorageKey> seen;
                const auto now = g_frame.load(std::memory_order_relaxed);
                if (now != frame) {
                    seen.clear();
                    frame = now;
                }
                if (seen.contains(storage)) return v;
                if (seen.size() >= 8192) {
                    native_feedback::event("graphics_read_limit");
                    return v;
                }
                seen.insert(storage);''')
    return text if '#include <set>' in text else '#include <set>\n' + text


def storage_descriptors(text):
    return terminal.insert(text, '            ii.imageView = storage_view(cb, texture, b.image, texture ? &view : nullptr);', '''
            if (texture && native_feedback::enabled()) {
                const auto* object = get<Texture>(texture);
                const auto* pool = object ? pool_at_gpu(object->gpu, nullptr) : nullptr;
                native_feedback::event("terminal_storage_image", 0, texture,
                                       object && object->image ? uint64_t(object->image->image) : 0,
                                       object ? object->gpu : 0, object ? object->storage_size : 0,
                                       pool ? pool->gpu : 0, uint64_t(st) << 32 | b.binding);
            }''', after=True)


def generate(game, runtime, presentation, output):
    private = terminal.PRIVATE
    if (not output.is_relative_to(private) or output == private or output.exists() or
        output.is_relative_to(presentation)):
        raise ValueError('choose a new private directory outside the presentation overlay')
    witness = output / 'terminal'
    graph = output / 'feedback'
    terminal.generate(game, runtime, witness, presentation, headless=True)
    feedback.generate(game, runtime, graph, compute_provenance=True, compute_images=True, graphics_images=True)
    mapping = json.loads((witness / 'mapping.json').read_text(encoding='utf-8'))
    graph_mapping = json.loads((graph / 'mapping.json').read_text(encoding='utf-8'))
    shared = {'nvn_state.cpp': terminal.patch_state, 'nvn_queue.cpp': terminal.patch_queue,
              'nvn_draw.cpp': terminal.patch_draw}
    if set(mapping) & set(graph_mapping) != set(shared):
        raise ValueError('unexpected overlap between terminal and feedback sources')
    mapping.update(graph_mapping)
    transforms = {**shared, 'nvn_copy.cpp': image_copy_source, 'nvn_sets.cpp': storage_descriptors,
                  'nvn_pipeline.cpp': sampled_storage}
    for name, transform in transforms.items():
        source = Path(mapping[name])
        text = terminal.rebase_includes(source.read_text(encoding='utf-8'), source.parent)
        text = transform(text)
        if name in shared:
            declaration = 'nvn_draw_state.h' if name == 'nvn_draw.cpp' else 'nvn.h'
            text = terminal.insert(text, f'#include "{declaration}"',
                                   f'#include "{(witness / "terminal_witness.h").as_posix()}"', after=True)
        target = output / name
        target.write_text(text, encoding='utf-8')
        mapping[name] = str(target)
    (output / 'mapping.json').write_text(json.dumps(mapping, indent=2) + '\n', encoding='utf-8')


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--presentation-overlay', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--game', type=Path, default=terminal.PRIVATE / 'game')
    parser.add_argument('--runtime', type=Path, default=terminal.PRIVATE / 'handoff-camera/staged/runtime/src')
    args = parser.parse_args()
    try:
        generate(args.game.resolve(), args.runtime.resolve(), args.presentation_overlay.resolve(), args.output.resolve())
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
