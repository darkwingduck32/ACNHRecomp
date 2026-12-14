"""Compose the verified water-wave v3 and World AO record overlays under private/."""
from argparse import ArgumentParser
from hashlib import sha256
import json
from pathlib import Path

from ..reference_capture.overlay import ROOT, insert
from .wave_record_overlay import patch_replay as compose_replay
from .wave_record_overlay import replace


PRIVATE = ROOT / 'private'
AO_PINS = {
    'nvn_draw.cpp': '13fbae26a06e6ef7170616df985d030155e0575e9e041b0c739f0e28785ac272',
    'nvn_debug.cpp': '975973cd37fdc799f3dc4474ffe2e84c910598a7849db52c3db98765ceaf7472',
    'nvn_replay.cpp': '1623ed75a3df1f1f98ac992fd67c18885440da8df0323a577eea2483f3e0efd7',
    'nvn_cmd.cpp': 'e64cff37a2259c0fb4cb328a307f4eed810df8da232a8ccf94e27ef3bd07cdf2',
}
WAVE_PINS = {
    'nvn_draw.cpp': 'bc8e41b6776f5e21b078abe1dadaf49b9f9bdfb84b2dedc9a00df795372f57dd',
    'nvn_state.cpp': 'a2ea8268a703851a3f3528320412c9070e55bbe50aa348fab9f3a2f80be2dde3',
    'nvn_replay.cpp': '46f899945714b92f77ea9d56a3155511c3f8a1f24012ec9684ac04e680101b64',
    'code_452.cpp': '2f25e56d9cfffc6bd05e31c6846d72adc1d4018101b6239eca23ed62f6752617',
    'code_454.cpp': 'cdae82564a7993705c84b739f1e36e73fab07dc2daab2e803a1605f4de348aa8',
}
CAPTURE_VERSIONS = (
    'e0bf10fd9bed86bec60d7ab2ab05ca25c3bb612d7a25411cdf9fef21c7eae894',
    'fa53d8c8fe1e4c60471c4233acd5f200b507a59487c619df4c7ba7e08ee75ec3',
)


def segment(text, first, last):
    if text.count(first) != 1 or text.count(last) != 1:
        raise ValueError(f'Expected one wave source slice from {first!r} to {last!r}')
    start = text.index(first)
    return text[start:text.index(last, start + len(first))].rstrip()


def compose_draw(ao, wave):
    ao = insert(ao, '#include <set>', '#include <tuple>', after=True)
    ao = insert(ao, '#include "nvn_draw_state.h"', '#include "wave_command_marker.h"', after=True)
    headers = segment(wave, '#include "material_stock.inc"', 'void draw_issue(VkCommandBuffer cb,')
    ao = insert(ao, 'void draw_issue(VkCommandBuffer cb,', headers + '\n')
    witness = segment(wave, '    if (indexed && emit) river_material_witness', '    trace_skin(indexed, c, vs, fs);')
    ao = insert(ao, '    trace_skin(indexed, c, vs, fs);', witness)

    original = ('        if (emit && !native_ao::try_splice(cb, t, c, vs, fs, vp, sc) &&\n'
                '                !native_ao::try_gaussian(cb, t, c, vs, fs, vp, sc)) '
                'p_vkCmdDrawIndexed(cb, count, uint32_t(std::max(1, c.i[3])), 0, c.i[1], uint32_t(c.i[2]));')
    marker_issue = segment(wave, '        if (emit && wave_command_marker::tagged(c)) {',
                           '        } else if (emit && !wave_native(cb, t, c, vs, fs, vp, sc)) {')
    ordinary_issue = original.lstrip().replace('!native_ao::try_gaussian(cb, t, c, vs, fs, vp, sc))',
                                               '!native_ao::try_gaussian(cb, t, c, vs, fs, vp, sc) &&\n'
                                               '                !wave_native(cb, t, c, vs, fs, vp, sc))')
    ao = replace(ao, original, marker_issue + '\n        } else ' + ordinary_issue)

    ao = insert(ao, '    if ((*t_bail)) return false;  // a parallel replay worker gave up the chunk:',
                '    const auto wave_witness = wave_before(cb, t, vs, fs);', after=True)
    ao = insert(ao, '    // NX_SNAP_FS=<hash>,<hash>[@<first draw>]: also snapshot after draws',
                '    wave_after(cb, wave_witness);')
    note = segment(wave, 'void native_river_material_note(', 'void draw_end_submit() {')
    ao = insert(ao, 'void draw_end_submit() {', note + '\n')
    return insert(ao, 'void draw_end_submit() {', '    wave_retire();', after=True)


def compose_readback(ao):
    ao = replace(ao, 'img.format == VK_FORMAT_R32_SFLOAT || img.format == VK_FORMAT_R16G16_SFLOAT',
                 'img.format == VK_FORMAT_R16_SFLOAT || img.format == VK_FORMAT_R32_SFLOAT || '
                 'img.format == VK_FORMAT_R16G16_SFLOAT')
    return replace(ao, 'snap.raw_format == VK_FORMAT_R16G16B16A16_SFLOAT ? 8 : 4',
                   'snap.raw_format == VK_FORMAT_R16_SFLOAT ? 2 :\n'
                   '                            snap.raw_format == VK_FORMAT_R16G16B16A16_SFLOAT ? 8 : 4')


def merge_headers(ao, wave):
    headers = dict(ao)
    for name, data in wave.items():
        if name in ao and data != ao[name]:
            pair = sha256(ao[name]).hexdigest(), sha256(data).hexdigest()
            if name != 'native_capture.h' or pair != CAPTURE_VERSIONS:
                raise ValueError(f'Conflicting private header {name}')
        else:
            headers[name] = data
    return headers


def mapping(path, pins):
    if not path.is_relative_to(PRIVATE):
        raise ValueError('Both parent overlays must be under private/')
    files = {name: Path(source).resolve()
             for name, source in json.loads(path.read_text(encoding='utf-8')).items()}
    if any(not file.is_relative_to(PRIVATE) for file in files.values()):
        raise ValueError('Both parent overlays must reference private sources')
    for name, pin in pins.items():
        if sha256(files[name].read_bytes()).hexdigest() != pin:
            raise ValueError(f'Unrecognized verified input {files[name]}')
    return files


def headers(directory):
    return {path.name: path.read_bytes() for path in (*directory.glob('*.h'), *directory.glob('*.inc'))}


def generate(ao_path, wave_path, output):
    if not output.is_relative_to(PRIVATE) or output.exists():
        raise ValueError('Choose a new private combined overlay directory')
    ao, wave = mapping(ao_path, AO_PINS), mapping(wave_path, WAVE_PINS)
    if (set(wave) - set(ao) != {'nvn_state.cpp', 'code_452.cpp', 'code_454.cpp'} or
            set(ao) - set(wave) != {'nvn_cmd.cpp'}):
        raise ValueError('The private overlays no longer have the expected source ownership')
    shared = merge_headers(headers(ao_path.parent), headers(wave_path.parent))
    draw = compose_draw(ao['nvn_draw.cpp'].read_text(encoding='utf-8'), wave['nvn_draw.cpp'].read_text(encoding='utf-8'))
    replay = compose_replay(ao['nvn_replay.cpp'].read_text(encoding='utf-8'))
    debug = compose_readback(ao['nvn_debug.cpp'].read_text(encoding='utf-8'))
    files = {**ao, 'nvn_state.cpp': wave['nvn_state.cpp'], 'code_454.cpp': wave['code_454.cpp']}
    units = {'nvn_draw.cpp': draw, 'nvn_replay.cpp': replay, 'nvn_debug.cpp': debug}
    # Relocate the water material guest unit so its quote include sees the same capture state as every AO unit.
    units['code_452.cpp'] = wave['code_452.cpp'].read_text(encoding='utf-8')
    output.mkdir(parents=True)
    for name, data in shared.items():
        (output / name).write_bytes(data)
    for name, source in units.items():
        file = output / name
        file.write_text(source, encoding='utf-8', newline='\n')
        files[name] = file
    (output / 'mapping.json').write_text(json.dumps({key: str(value) for key, value in files.items()}, indent=2) + '\n',
                                         encoding='utf-8')


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--ao', type=Path, required=True, help='Mapping from gaussian-native-overlay')
    parser.add_argument('--wave', type=Path, required=True, help='Mapping from wave-marker-overlay-v3')
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    try:
        generate(args.ao.resolve(), args.wave.resolve(), args.output.resolve())
    except (OSError, KeyError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
