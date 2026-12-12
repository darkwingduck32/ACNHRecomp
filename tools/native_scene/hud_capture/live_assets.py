"""Describe the clock texture slot and its bounded C++ lookups."""
from dataclasses import replace
import json

from ..snapshot import Texture
from .atlas import SYSTEM_B, SYSTEM_L, build_clock_atlas, read_labels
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


def cpp_runtime_clock_catalog(texture, labels, tint):
    rgba = '{' + ', '.join(f'{float(value).hex()}f' for value in tint) + '}'
    sections = [
        f'inline constexpr uint32_t atlas_texture = {texture};',
        f'inline constexpr std::array<float, 4> clock_tint = {rgba};',
        '''namespace clock_layout = ::native_scene::clock_atlas;
template<std::size_t N>
constexpr auto clock_glyphs(const std::array<clock_layout::Glyph, N>& cells) {
    std::array<Glyph, N> glyphs{};
    for (std::size_t i = 0; i < N; ++i) {
        const auto& glyph = cells[i];
        glyphs[i] = {glyph.character, glyph.cell.width, glyph.cell.height, clock_layout::uv(glyph.cell)};
    }
    return glyphs;
}
inline constexpr auto small_glyphs = clock_glyphs(clock_layout::small_glyphs);
inline constexpr auto large_glyphs = clock_glyphs(clock_layout::large_glyphs);''',
    ]
    for name in ('colon', 'colon_lower', 'line', 'line_center', 'line_right'):
        inset = ', 1' if name == 'line_center' else ''
        sections.append(f'inline constexpr Mask {name} = '
                        f'{{clock_layout::{name}.width, clock_layout::uv(clock_layout::{name}{inset})}};')
    for name, values in (('month_labels', labels.months), ('meridiem_labels', labels.meridiem)):
        sections.append(f'inline constexpr std::string_view {name}[] = {{' +
                        ', '.join(map(json.dumps, values)) + '};')
    sections.append('inline constexpr auto weekday_masks = [] {')
    sections.append('    std::array<Weekday, clock_layout::weekday_masks.size()> weekdays{};')
    sections.append('    for (std::size_t i = 0; i < weekdays.size(); ++i) {')
    sections.append('        const auto& day = clock_layout::weekday_masks[i];')
    sections.append('        weekdays[i] = {day.label, day.logical_width, clock_layout::uv(day.cell)};')
    sections.append('    }')
    sections.append('    return weekdays;')
    sections.append('}();')
    sections.extend(f'static_assert(weekday_masks[{i}].label == {json.dumps(day)});'
                    for i, day in enumerate(labels.weekdays))
    return '\n'.join(sections) + '\n'


def add_clock_catalog(scene, romfs, untiler, output, *, runtime=False):
    slot = len(scene.textures)
    metadata = {'clock_texture': slot, 'clock_locale': 'USen'}
    manifest = output / 'live-clock-atlas-slot.txt'
    if runtime:
        catalog = cpp_runtime_clock_catalog(slot, read_labels(romfs), clock_tint(romfs))
        texture = Texture(1, 1, bytes(4))
        manifest.write_text(f'{slot}\n', encoding='ascii')
        metadata['clock_runtime'] = True
    else:
        atlas = build_clock_atlas(romfs, untiler)
        catalog = cpp_clock_catalog(slot, atlas, clock_tint(romfs))
        texture = atlas.texture
        manifest.unlink(missing_ok=True)
    (output / 'live_clock_catalog.h').write_text(catalog, encoding='ascii')
    return replace(scene, textures=(*scene.textures, texture)), metadata
