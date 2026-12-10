"""Serialize the resident native clock atlas and its bounded C++ lookup table."""
from dataclasses import replace
import json

from .atlas import SYSTEM_B, SYSTEM_L, build_clock_atlas
from .composition import clock_tint


def cpp_clock_catalog(texture, atlas, tint):
    def floats(values):
        return '{' + ', '.join(f'{float(value).hex()}f' for value in values) + '}'

    lines = [f'inline constexpr uint32_t atlas_texture = {texture};',
             f'inline constexpr std::array<float, 4> clock_tint = {floats(tint)};']
    for font, table in ((SYSTEM_B, 'small_glyphs'), (SYSTEM_L, 'large_glyphs')):
        lines.append(f'inline constexpr Glyph {table}[] = {{')
        lines.extend(f'    {{{ord(character)}, {glyph.size[0]}, {glyph.size[1]}, {floats(glyph.uv)}}},'
                     for character, glyph in atlas.glyphs[font].items() if all(glyph.size))
        lines.append('};')
    for name in ('colon', 'colon_lower', 'line', 'line_center', 'line_right'):
        lines.append(f'inline constexpr Mask {name} = {{{atlas.masks[name].size[0]}, {floats(atlas.masks[name].uv)}}};')
    for name, labels in (('month_labels', atlas.labels.months), ('meridiem_labels', atlas.labels.meridiem)):
        lines.append(f'inline constexpr std::string_view {name}[] = {{' + ', '.join(map(json.dumps, labels)) + '};')
    lines.append('inline constexpr Weekday weekday_masks[] = {')
    for label in atlas.labels.weekdays:
        lines.append(f'    {{{json.dumps(label)}, {float(atlas.week_widths[label]).hex()}f, '
                     f'{floats(atlas.masks[label].uv)}}},')
    lines.append('};')
    return '\n'.join(lines) + '\n'


def add_clock_catalog(scene, romfs, untiler, output):
    atlas = build_clock_atlas(romfs, untiler)
    slot = len(scene.textures)
    (output / 'live_clock_catalog.h').write_text(cpp_clock_catalog(slot, atlas, clock_tint(romfs)), encoding='ascii')
    return replace(scene, textures=(*scene.textures, atlas.texture)), {'clock_texture': slot, 'clock_locale': 'USen'}
