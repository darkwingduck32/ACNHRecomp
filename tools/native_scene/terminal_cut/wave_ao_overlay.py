"""Compose the closed-window terminal observer with the verified direct-channel AO and wave player."""
from argparse import ArgumentParser
from hashlib import sha256
import json
from pathlib import Path

from ..feedback import overlay as feedback
from . import headless_cut_overlay as cut
from . import overlay as terminal


PRIVATE = terminal.PRIVATE
TERMINAL = PRIVATE / 'native-render-feedback/terminal-cut/headless-cut-composed'
OBSERVER = TERMINAL.with_name('headless-audit-composed')
WAVE_AO = PRIVATE / 'native-direct-wave-ao/overlay'
COMPOSED = {'code_446.cpp', 'nvn_state.cpp', 'nvn_draw.cpp', 'nvn_debug.cpp'}
AO_ONLY = {'code_452.cpp', 'code_454.cpp', 'code_468.cpp', 'nvn_cmd.cpp', 'nvn_replay.cpp'}
OVERLAP = COMPOSED | {'code_452.cpp', 'code_468.cpp', 'code_1220.cpp', 'code_1221.cpp', 'code_1245.cpp',
                      'nvn_vk.cpp'}
WAVE_FALLBACK = '                !wave_native(cb, t, c, vs, fs, vp, sc)) p_vkCmdDrawIndexed'


def load_mapping(directory):
    data = json.loads((directory / 'mapping.json').read_text(encoding='utf-8'))
    parsed = {name: Path(path).resolve() for name, path in data.items()}
    if not all(path.is_relative_to(PRIVATE) and path.is_file() for path in parsed.values()):
        raise ValueError('composition needs the exact staged private inputs')
    return parsed


def load(parent, name):
    path = parent[name]
    source = path.read_text(encoding='utf-8')
    if name == 'nvn_draw.cpp':
        # The verified composite generator inserted a blank line after each original line.
        source = source.replace('\n\n', '\n')
    return terminal.rebase_includes(source, path.parent)


def note_source(text, anchor, witness, observer):
    text = terminal.insert(text, anchor, f'#include "{witness.as_posix()}"', after=True)
    return f'#include "{(observer / "feedback/feedback.h").as_posix()}"\n' + text


def patch_stock_graph(text):
    # AO/wave can end rendering again before draw() returns. Save the physical destinations
    # beside draw_issue while its pass is open, and still publish only successful draw calls.
    text = terminal.insert(text, 'void draw_issue(VkCommandBuffer cb,',
                           'thread_local std::array<uint64_t, 9> feedback_draw_targets;\n')
    text = terminal.insert(text, '    set_dynamic(cb, vp, sc);', '''
    if (native_feedback::active_draw && *g_rendering) {
        for (uint32_t i = 0; i < t.color_count; ++i)
            if (t.colors[i] && (*g_state).mask.mask[i] && (*g_pass_images)[i])
                feedback_draw_targets[i] = uint64_t((*g_pass_images)[i]->image);
        if (t.depth && (*g_state).depth.depth_write && (*g_pass_images)[8])
            feedback_draw_targets[8] = uint64_t((*g_pass_images)[8]->image);
    }''', after=True)
    text = feedback.graphics_draws(text)
    start = text.index('        const bool drawn = draw(cb, t, mode, indexed, c);')
    end = text.index('        return drawn;', start)
    return text[:start] + '''        feedback_draw_targets.fill(0);
        const bool drawn = draw(cb, t, mode, indexed, c);
        if (drawn && feedback.count) {
            if (feedback.overflow || std::none_of(feedback_draw_targets.begin(), feedback_draw_targets.end(),
                                                   [](uint64_t image) { return image != 0; }))
                native_feedback::event("graphics_read_limit");
            for (uint64_t image : feedback_draw_targets)
                if (image) feedback.publish(image);
        }
''' + text[end:]


def patch_draw(text, witness, observer):
    text = feedback.render_attachments(feedback.synchronous_compute(text))
    text = terminal.patch_draw(patch_stock_graph(text))
    text = note_source(text, '#include "nvn_draw_state.h"', witness, observer)
    text = cut.include_window(text)
    text = terminal.insert(text, 'void draw_issue(VkCommandBuffer cb,', cut.include('headless_cut_issue.inc') + '\n')
    if text.count(WAVE_FALLBACK) != 1:
        raise ValueError('expected one ordinary issue after AO, Gaussian and wave guards')
    return text.replace(WAVE_FALLBACK, WAVE_FALLBACK.replace(
        ')) p_vkCmdDrawIndexed', ') && !terminal_cut_issue(t, c, vs, fs, vp, sc)) p_vkCmdDrawIndexed'))


def patch_state(text, witness, observer):
    return note_source(terminal.patch_state(feedback.counter_record(text)), '#include "nvn.h"', witness, observer)


def patch_debug(text, observer):
    text = cut.patch_debug(text)
    # Raw packing only for the application's existing wave witness tags and image types.
    # Pending snapshots still make the terminal guard use stock.
    wave_raw = '''
    const bool wave_extent = img.width == 256 && img.height == 256 && img.levels == 1 && img.layers == 1;
    const bool wave_raw = wave_extent &&
        ((draw == 0xd4000001 && img.format == VK_FORMAT_R16_SFLOAT) ||
         ((draw == 0xd4000002 || draw == 0xd4000003 || draw == 0xd4000005 || draw == 0xd4000007) &&
          img.format == VK_FORMAT_R16G16_SFLOAT));
'''
    text = terminal.insert(text, '    static const bool raw = std::getenv("NX_SNAP_RAW") != nullptr;', wave_raw)
    marker = '((raw || world_ao) &&'
    if text.count(marker) != 1:
        raise ValueError('expected the verified world AO raw snapshot branch')
    text = text.replace(marker, '((raw || world_ao || wave_raw) &&')
    text = terminal.insert(text, '    Snap snap;', '''
    if (native_feedback::enabled())
        native_feedback::event("terminal_proof_snapshot", 0, uint64_t(img.image), draw,
                               uint32_t(img.format), uint64_t(img.width) << 32 | img.height);''')
    return f'#include "{(observer / "feedback/feedback.h").as_posix()}"\n' + text


def generate(ao, terminal_overlay, observer, out):
    if any(not path.is_relative_to(PRIVATE) for path in (ao, terminal_overlay, observer, out)) or out.exists():
        raise ValueError('choose a new private output and local verified overlays')
    wave = load_mapping(ao)
    stock = load_mapping(terminal_overlay)
    plan = json.loads((ao / 'build-inputs.json').read_text(encoding='utf-8'))
    if wave.keys() != plan.keys() or any(sha256(path.read_bytes()).hexdigest() != plan[name]['sha256']
                                        for name, path in wave.items()):
        raise ValueError('the verified AO/wave parent changed')
    if {name for name in wave.keys() & stock.keys() if wave[name] != stock[name]} != OVERLAP:
        raise ValueError('unexpected overlapping source route')
    witness = observer / 'terminal/terminal_witness.h'
    if not witness.is_file() or not (observer / 'feedback/feedback.h').is_file():
        raise ValueError('the closed-window observer must already be staged')
    publisher = ao / 'present_channel.h'
    patched = cut.patch_publisher(publisher.read_text(encoding='utf-8'))
    if patched != (terminal_overlay / 'scene/present_channel.h').read_text(encoding='utf-8'):
        raise ValueError('the AO and terminal players need the same publisher after adding its receipt')

    scene = out / 'producer'
    scene.mkdir(parents=True)
    for file in ao.iterdir():
        if file.suffix in ('.h', '.inc'):
            value = patched.encode() if file == publisher else file.read_bytes()
            (scene / file.name).write_bytes(value)
    consumer = wave['code_446.cpp']
    if consumer.parent != ao:
        raise ValueError('expected the composed AO consumer')
    (scene / consumer.name).write_bytes(consumer.read_bytes())
    result = {**stock, **{name: wave[name] for name in AO_ONLY}, consumer.name: scene / consumer.name}
    transforms = {'nvn_draw.cpp': lambda text: patch_draw(text, witness, observer),
                  'nvn_state.cpp': lambda text: patch_state(text, witness, observer),
                  'nvn_debug.cpp': lambda text: patch_debug(text, observer)}
    for name, transform in transforms.items():
        file = out / name
        file.write_text(transform(load(wave, name)), encoding='utf-8', newline='\n')
        result[name] = file

    (out / 'mapping.json').write_text(json.dumps({name: str(path) for name, path in result.items()}, indent=2) + '\n',
                                      encoding='utf-8')
    (out / 'rebuild.json').write_text(json.dumps(sorted(COMPOSED), indent=2) + '\n', encoding='utf-8')


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--ao-wave', type=Path, default=WAVE_AO)
    parser.add_argument('--terminal', type=Path, default=TERMINAL)
    parser.add_argument('--observer', type=Path, default=OBSERVER)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    try:
        generate(args.ao_wave.resolve(), args.terminal.resolve(), args.observer.resolve(), args.output.resolve())
    except (OSError, KeyError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
