"""Retire the qualified final-copy marker before generic draw replay."""
from argparse import ArgumentParser
import json
from pathlib import Path
import re

from . import headless_cut_overlay as cut
from . import overlay as terminal
from .wave_ao_overlay import load_mapping


PARENT = terminal.PRIVATE / 'native-render-feedback/terminal-cut/recording-marker-v2'
RETIRE = re.compile(r'terminal-retire (\d+) ([\da-f]+) ([\da-f]+)')
STOCK_SETUP = re.compile(r'terminal-stock-setup (\d+)')
REPLAY_DECL = 'void replay_cmd(VkCommandBuffer& cb, Targets& st, const Cmd& c, const CmdList& list) {'


def patch_replay(text):
    text = terminal.insert(text, REPLAY_DECL, 'bool try_retire_terminal_draw(VkCommandBuffer, const Targets&, const Cmd&);\n')
    return terminal.insert(text, '        draw_command(cb, draw, list, st);',
                           '        if (admit && try_retire_terminal_draw(cb, st, draw)) return;')


def patch_draw(text):
    start = text.index('    if (indexed && emit && terminal_witness::in_window(terminal_witness::frame()) &&')
    end = text.index('    trace_skin(indexed, c, vs, fs);', start)
    witness = text[start:end]
    if witness.count('log("terminal-witness replay ') != 1:
        raise ValueError('expected the original terminal draw witness')
    text = text[:start] + '    terminal_report_draw(t, indexed, emit, c, vs, fs, vp, sc);\n' + text[end:]
    text = terminal.insert(text, 'void draw_issue(VkCommandBuffer cb,', '''void terminal_report_draw(const Targets& t, bool indexed, bool emit, const Cmd& c,
                          const ShaderInfo* vs, const ShaderInfo* fs, const VkViewport& vp, const VkRect2D& sc) {
''' + witness + '}\n')
    text = terminal.insert(text, 'bool draw(VkCommandBuffer cb, const Targets& t, uint32_t mode, bool indexed, const Cmd& c) {', '''
    if (c.a[6] == 0x384a400 && terminal_headless_cut::retirement_enabled() &&
        terminal_headless_cut::in_scope(terminal_witness::frame()))
        log("terminal-stock-setup %llu", terminal_witness::Word(terminal_witness::frame()));''', after=True)
    return terminal.insert(text, 'void native_river_material_note(', cut.include('retire_draw.inc') + '\n')


def verify_retirement(lines, decisions, recording, surface, *, enabled):
    retired = {}
    stock_setup = set()
    for line in lines:
        if line.startswith('terminal-stock-setup '):
            match = STOCK_SETUP.fullmatch(line)
            if not enabled or not match or int(match[1]) in stock_setup:
                raise ValueError('invalid or duplicate terminal stock draw setup')
            stock_setup.add(int(match[1]))
        elif not line.startswith('terminal-retire '):
            continue
        else:
            match = RETIRE.fullmatch(line)
            if not enabled or not match:
                raise ValueError('invalid or unrequested terminal replay retirement')
            frame, texture, image = int(match[1]), int(match[2], 16), int(match[3], 16)
            if frame in retired or not texture or not image:
                raise ValueError(f'duplicate or unresolved terminal replay retirement at frame {frame}')
            retired[frame] = texture, image
    if enabled:
        skipped = {row['replay_frame'] for row in decisions if row['outcome'] == 'skip'}
        stock = {row['replay_frame'] for row in decisions if row['outcome'] == 'stock'}
        admitted = {row['replay_frame'] for row in recording if row['admitted'] and row['outcome'] == 'skip'}
        if retired.keys() != skipped or not skipped <= admitted or stock_setup != stock:
            raise ValueError('skipped terminal draw did not prove retirement before stock setup')
    acquired = {row['replay_frame']: (int(row['guest_texture'], 16), int(row['image'], 16)) for row in surface}
    if any(acquired.get(frame) != identity for frame, identity in retired.items()):
        raise ValueError('retired terminal operation did not match the acquired window image')
    return [dict(replay_frame=frame, guest_texture=hex(texture), image=hex(image))
            for frame, (texture, image) in sorted(retired.items())]


def generate(parent, out):
    if not parent.is_relative_to(terminal.PRIVATE) or not out.is_relative_to(terminal.PRIVATE) or out.exists():
        raise ValueError('choose a new private output and the verified terminal marker overlay')
    mapping = load_mapping(parent)
    units = {'nvn_replay.cpp': patch_replay, 'nvn_draw.cpp': patch_draw}
    out.mkdir(parents=True)
    for name, patch in units.items():
        source = mapping[name]
        if not source.is_relative_to(parent):
            raise ValueError(f'expected {name} from the terminal marker overlay')
        text = terminal.rebase_includes(source.read_text(encoding='utf-8'), source.parent)
        target = out / name
        target.write_text(patch(text), encoding='utf-8', newline='\n')
        mapping[name] = target
    (out / 'mapping.json').write_text(json.dumps({name: str(path) for name, path in mapping.items()}, indent=2) + '\n',
                                      encoding='utf-8')
    (out / 'rebuild.json').write_text(json.dumps(sorted(units), indent=2) + '\n', encoding='utf-8')


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--parent', type=Path, default=PARENT)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    try:
        generate(args.parent.resolve(), args.output.resolve())
    except (OSError, KeyError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
