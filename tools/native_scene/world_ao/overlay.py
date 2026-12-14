"""Stage a read-only three-frame World AO witness on the pinned 3.0.3 player."""

from argparse import ArgumentParser
from hashlib import sha256
import json
from pathlib import Path
import shutil
import subprocess
from struct import unpack

from ..reference_capture import overlay as reference
from .inputs import base_geometry, stage_config
from .verify import fnv_index


HERE = Path(__file__).resolve().parent
PRIVATE = reference.ROOT / 'private'
OPCODES = {0x1571954: 0x3D9B6F00, 0x1571A60: 0x3D9B9F21,
           0x1571A6C: 0x3D9BAB20, 0x1571A70: 0x3DDB6F04}
DRAW_SHA256 = 'e5a8c724d82fd589e863e1e5168cf029ce6e7542409fbddce3fd3bb36ffffa1f'
DEBUG_SHA256 = 'a3fdd23530b10e6948ab2d4cc44a97f071b98e34d7604954b74fa8ed4b00e638'
REPLAY_SHA256 = '88b3f75d62088ea586237052f8f429e922f6bb9860015d7af00aa9733cd196b7'
RECORD_SHA256 = '7f80c0eda7982376ee7486a9118f7a362da0db780c9bb53a2f8f268e69722ca3'
DEFAULT_GLSLANG = PRIVATE / 'third_party/glslang-16.6.0/bin/glslang.exe'


def replace(text, old, new):
    if text.count(old) != 1:
        raise ValueError(f'Expected exactly one World AO anchor {old!r}')
    return text.replace(old, new, 1)


def raw_snapshots(debug):
    debug = replace(debug, 'void debug_snapshot(VkCommandBuffer cb, GpuImage& img, uint64_t draw) {',
                    'void debug_snapshot(VkCommandBuffer cb, GpuImage& img, uint64_t draw) {\n'
                    '    const bool world_ao = (draw & 0xfffff00000000000ull) == 0xa038600000000000ull;')
    debug = replace(debug, '    if (!img.image || !(img.aspect & VK_IMAGE_ASPECT_COLOR_BIT)) return;\n    Snap snap;',
                    '    if (!img.image || (!(img.aspect & VK_IMAGE_ASPECT_COLOR_BIT) &&\n'
                    '                       !(world_ao && img.format == VK_FORMAT_D32_SFLOAT))) return;\n    Snap snap;')
    debug = replace(debug, 'const bool wide = raw_early && img.format == VK_FORMAT_R16G16B16A16_SFLOAT;',
                    'const bool wide = (world_ao || raw_early) && img.format == VK_FORMAT_R16G16B16A16_SFLOAT;')
    debug = replace(debug, '    if (raw && (img.format == VK_FORMAT_R32_SFLOAT',
                    '    if ((world_ao && img.format == VK_FORMAT_D32_SFLOAT) ||\n'
                    '        ((raw || world_ao) && (img.format == VK_FORMAT_R32_SFLOAT')
    debug = replace(debug, 'img.format == VK_FORMAT_R32_UINT || img.format == VK_FORMAT_R8G8B8A8_UNORM || wide)) {',
                    'img.format == VK_FORMAT_R32_UINT || img.format == VK_FORMAT_R8G8B8A8_UNORM || wide))) {')
    debug = replace(debug, '        r.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};\n        r.imageOffset',
                    '        r.imageSubresource = {img.aspect, 0, 0, 1};\n        r.imageOffset')
    debug = replace(debug, '        if (snap.raw_format == VK_FORMAT_R16G16B16A16_SFLOAT &&',
                    '        const bool world_ao = (snap.draw & 0xfffff00000000000ull) == 0xa038600000000000ull;\n'
                    '        if (!world_ao && snap.raw_format == VK_FORMAT_R16G16B16A16_SFLOAT &&')
    return replace(debug, '                std::fwrite(p, 4, size_t(snap.w) * snap.h, f);',
                   '                std::fwrite(p, snap.raw_format == VK_FORMAT_R16G16B16A16_SFLOAT ? 8 : 4,\n'
                   '                            size_t(snap.w) * snap.h, f);')


def splice_draw(replay):
    replay = replace(replay, '#include "ao_stock.h"', '#include "splice.h"')
    replay = replace(replay, '        if (emit) p_vkCmdDrawIndexed(cb, count,',
                     '        if (emit && !native_ao::try_splice(cb, t, c, vs, fs, vp, sc) &&\n'
                     '                !native_ao::try_gaussian(cb, t, c, vs, fs, vp, sc)) p_vkCmdDrawIndexed(cb, count,')
    replay = reference.insert(replay, 'uint32_t gathered = gather_textures(*shaders);',
                              '    if (!*t_bail) native_ao::before_blur(cb, t, fs);', after=True)
    return reference.insert(replay,
                            '(*g_pass_written) |= ((1u << t.color_count) - 1) | ((*g_state).depth.depth_write',
                            '    native_ao::after_base(cb, t, emit);\n'
                            '    native_ao::observe_gaussian(cb, t, c, vs, fs, vp, sc, emit);\n'
                            '    native_ao::after_blur(cb, t, fs, emit);', after=True)


def observe_lists(replay):
    replay = reference.insert(replay, '#include "nvn_draw_state.h"',
                              '#include "list_probe.h"\n#include "splice.h"', after=True)
    replay = reference.insert(replay, '    auto before = [&](const Cmd& c, int op_depth) {', '    size_t ordinal = 0;')
    replay = reference.insert(replay, 'cb = frame_chunk(frame_cb(cb), (*replay::g_stats).done, pass_open());',
                              '        native_ao::observe_recorded(st, list, ordinal, op_depth, c);', after=True)
    replay = replace(replay, '    for (const Cmd& c : list.cmds) {', """    for (ordinal = 0; ordinal < list.cmds.size(); ++ordinal) {
        const Cmd& c = list.cmds[ordinal];
        if (auto batch = native_ao::prepare_batch(st, list, ordinal, depth, submit_command_list)) {
            native_ao::snapshot_before_batch(cb, st);
            {
                native_ao::ArmedBatch arm(&*batch);
                before(c, depth);
                replay_cmd(cb, st, c, list);
                before(list.cmds[ordinal + 1], depth);
                replay_list(cb, st, *batch->leaf, depth + 1);
            }
            cb = frame_cb(cb);
            if (batch->committed) {
                const Cmd& final_bind = list.cmds[batch->last - 1];
                before(final_bind, depth);
                replay_cmd(cb, st, final_bind, list);
                ordinal = batch->last;
            } else {
                ++ordinal;  // The first bind and child already took the normal stock route.
            }
            continue;
        }""")
    replay = reference.insert(replay, '            const auto addresses = visible_addresses(list, c);', """
            auto recorded = native_ao::prepare_recorded(st, list, ordinal, depth, addresses, submit_command_list);
            if (recorded) native_ao::snapshot_before_batch(cb, st);
            uint32_t expanded = 0;""", after=True)
    replay = replace(replay, 'if (depth < 8 && addresses.size() > 1 && !tc',
                     'if (!native_ao::recorded_marker(c) && depth < 8 && addresses.size() > 1 && !tc')
    replay = replace(replay, '                if (depth >= 8) continue;\n                if (!leaf) {',
                     '                if (depth >= 8) continue;\n'
                     '                native_ao::ArmedBatch arm(recorded && !expanded ? &*recorded : nullptr);\n'
                     '                ++expanded;\n'
                     '                if (!leaf) {')
    return replace(replay, """                cb = frame_cb(cb);
            }
            continue;
        }
        before(c, depth);""", """                cb = frame_cb(cb);
                if (recorded && recorded->committed) {
                    const Cmd final_bind = visible_uniform(addresses.back());
                    before(final_bind, depth);
                    replay_cmd(cb, st, final_bind, list);
                    break;
                }
            }
            native_ao::observe_expansion(c, list, expanded, recorded && recorded->committed);
            continue;
        }
        before(c, depth);""")


def splice_consumer(text):
    text = reference.insert(text, 'void main_0146B080(nx::CPU& NX_RESTRICT c) {',
                            '    native_ao::RecordingConsumer ao_consumer(c.x[30] - NXB);', after=True)
    text = reference.insert(text, '    native_capture::accepted(nx::ld<uint64_t>(x29-0x10),x19,',
                            '    ao_consumer.accept(nx::ld<uint64_t>(x29-0x10),x19,\n'
                            '                       uint32_t(nx::ld<uint64_t>(x29-0x18)));', after=True)
    anchors = [line for line in text.splitlines() if 'x30 = NXB + 0x146b328ull;' in line]
    if len(anchors) != 1:
        raise ValueError('expected one pinned AO uniform-forwarder call')
    line, = anchors
    direct = """
        if (native_ao::RecordedPair pair; ao_consumer.record(c, t, x20, x28, pair)) {
            x0 = c.x[0] = pair.buffer;
            x1 = c.x[1] = 1;
            x2 = c.x[2] = pair.handle_address;
            x3 = c.x[3] = UINT32_MAX;
            x4 = c.x[4] = 192;
            c.x[6] = pair.uniform_thunk;
            x8 = c.x[8] = pair.call_thunk;
            x9 = c.x[9] = 0x260;
            x10 = c.x[10] = pair.model_data;
            x11 = c.x[11] = pair.entries;
            x12 = c.x[12] = pair.entry_flags;
            x30 = c.x[30] = NXB + 0x146b404ull;
            goto L_146B17C;
        }
        nx::call(c, t);
        """
    return replace(text, line, replace(line, 'nx::call(c, t);', direct))


def splice_recording(text):
    text = reference.insert(text, '#include "nvn_visible_run.h"',
                            '#include "nvn_draw_state.h"\n#include "recorded_marker.h"', after=True)
    text = reference.insert(text, '    list->handle = h;', '    native_ao::observe_sealed(*list);', after=True)
    return text + '\n#include "recording.h"\n'


def stage_splice(output, runtime, mapping, romfs, compiler):
    positions, indices = base_geometry(romfs)
    height, near, far = stage_config(romfs)
    digest = fnv_index(indices)
    vertices = ',\n    '.join('{' + ', '.join(f'{float(v).hex()}f' for v in position) + '}' for position in positions)
    elements = ', '.join(str(index) for index in indices)
    (output / 'owned_world_ao.h').write_text(
        '#pragma once\n\n#include <array>\n#include <cstdint>\n\nnamespace native_ao {\n'
        f'inline constexpr std::array<std::array<float, 3>, 4> owned_positions{{{{\n    {vertices},\n}}}};\n'
        f'inline constexpr std::array<uint16_t, 6> owned_indices{{{elements}}};\n'
        f'inline constexpr uint64_t owned_index_digest = 0x{digest:016x}ull;\n'
        f'inline constexpr float world_height = {height.hex()}f;\n'
        f'inline constexpr float world_near = {near.hex()}f;\n'
        f'inline constexpr float world_far = {far.hex()}f;\n'
        '}  // namespace native_ao\n', encoding='utf-8')
    for stage in ('vert', 'frag'):
        name = f'world_ao_{stage}_spv'
        subprocess.run([compiler, '--target-env', 'vulkan1.0', '-DNX_WORLD_AO_SPLICE=1', '--vn', name,
                        '-o', output / f'{name}.h', HERE / f'world_ao.{stage}'], check=True)
        blur_name = f'gaussian_{stage}_spv'
        subprocess.run([compiler, '--target-env', 'vulkan1.0', '--vn', blur_name,
                        '-o', output / f'{blur_name}.h', HERE / f'gaussian.{stage}'], check=True)
    consumer = Path(mapping['code_446.cpp'])
    text = reference.insert(consumer.read_text(encoding='utf-8'), '    native_capture::enqueue(x24,x8,x1,',
                            '    native_ao::remember_placement(x24,x8,x1,nx::ld<uint64_t>(x29-8),x30-NXB);', after=True)
    consumer.write_text('#include "record_source.h"\n' + splice_consumer(text), encoding='utf-8')
    author = Path(mapping['code_468.cpp'])
    text = reference.insert(author.read_text(encoding='utf-8'), '    native_ao::observe_author(x21, x24, NXB);',
                            '    native_ao::remember_world(x21,x24,NXB,x30-NXB);', after=True)
    author.write_text('#include "splice_source.h"\n' + text, encoding='utf-8')
    original_debug = (runtime / 'nvn/nvn_debug.cpp').read_bytes()
    if sha256(original_debug).hexdigest() != DEBUG_SHA256:
        raise ValueError('unrecognized World AO debug readback source')
    debug = output / 'nvn_debug.cpp'
    debug.write_text(raw_snapshots(original_debug.decode('utf-8').replace('\r\n', '\n')), encoding='utf-8')
    mapping['nvn_debug.cpp'] = str(debug)
    original_replay = (runtime / 'nvn/nvn_replay.cpp').read_bytes()
    if sha256(original_replay).hexdigest() != REPLAY_SHA256:
        raise ValueError('unrecognized World AO command-list source')
    replay = output / 'nvn_replay.cpp'
    replay.write_text(observe_lists(original_replay.decode('utf-8').replace('\r\n', '\n')), encoding='utf-8')
    mapping['nvn_replay.cpp'] = str(replay)
    original_record = (runtime / 'nvn/nvn_cmd.cpp').read_bytes()
    if sha256(original_record).hexdigest() != RECORD_SHA256:
        raise ValueError('unrecognized World AO command-list recording source')
    recording = output / 'nvn_cmd.cpp'
    recording.write_text(splice_recording(original_record.decode('utf-8').replace('\r\n', '\n')), encoding='utf-8')
    mapping['nvn_cmd.cpp'] = str(recording)
    for name in ('source_roster.h', 'splice_source.h', 'record_source.h', 'recorded_marker.h', 'recording.h', 'splice.h',
                 'list_probe.h', 'gaussian_contract.h', 'gaussian_splice.h', 'gaussian_witness.h'):
        shutil.copyfile(HERE / name, output / name)


def generate(game, generated, runtime, output, *, romfs=None, compiler=DEFAULT_GLSLANG):
    exefs, analysis = game / 'exefs/main', game / 'analysis/main.bin'
    reference.verify_inputs(exefs, analysis)
    with analysis.open('rb') as source:
        for offset, word in OPCODES.items():
            source.seek(offset)
            if unpack('<I', source.read(4))[0] != word:
                raise ValueError(f'unrecognized World AO author at {offset:#x}')
    draw = (runtime / 'nvn/nvn_draw.cpp').read_bytes()
    if sha256(draw).hexdigest() != DRAW_SHA256:
        raise ValueError('unrecognized World AO draw observation source')
    replay = draw.decode('utf-8')
    replay = reference.insert(replay, '#include "nvn_draw_state.h"', '#include "ao_stock.h"', after=True)
    replay = reference.insert(replay, '    trace_skin(indexed, c, vs, fs);',
                              '    native_ao::observe_stock(t, indexed, c, vs, fs, vp, sc);')
    if romfs is not None:
        replay = splice_draw(replay)

    reference.generate(exefs, analysis, generated, output)
    mapping_file = output / 'mapping.json'
    mapping = json.loads(mapping_file.read_text(encoding='utf-8'))
    source = Path(mapping['code_468.cpp'])
    author = reference.insert(source.read_text(encoding='utf-8'), '    native_capture::context(x24,x30-NXB);',
                              '    native_ao::observe_author(x21, x24, NXB);', after=True)
    source.write_text('#include "ao_source.h"\n' + author, encoding='utf-8')
    for name in ('ao_source.h', 'ao_stock.h'):
        shutil.copyfile(HERE / name, output / name)
    draw_source = output / 'nvn_draw.cpp'
    draw_source.write_text(replay, encoding='utf-8')
    mapping['nvn_draw.cpp'] = str(draw_source)
    if romfs is not None:
        stage_splice(output, runtime, mapping, romfs, compiler)
    mapping_file.write_text(json.dumps(mapping, indent=2) + '\n', encoding='utf-8')


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--game', type=Path, default=PRIVATE / 'game')
    parser.add_argument('--generated', type=Path, default=PRIVATE / 'handoff-camera/gen/main')
    parser.add_argument('--runtime', type=Path, default=PRIVATE / 'handoff-camera/staged/runtime/src')
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--splice-romfs', type=Path, help='Stage the opt-in native splice using these authored assets')
    parser.add_argument('--glslang', type=Path, default=DEFAULT_GLSLANG)
    args = parser.parse_args()
    output = args.output.resolve()
    if not output.is_relative_to(PRIVATE) or output.exists():
        parser.error('choose a new output directory under private/')
    generate(args.game, args.generated, args.runtime, output, romfs=args.splice_romfs, compiler=args.glslang)


if __name__ == '__main__':
    main()
