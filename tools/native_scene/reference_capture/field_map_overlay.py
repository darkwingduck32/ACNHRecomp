"""Enroll the live outdoor terrain grid and its authored model selectors."""
import json
from collections import defaultdict
from pathlib import Path

from ..bfres_geometry import _Bfres, _resource_member
from ..hud_capture.minimap import read_unit_models
from ..shoreline.selection import read_outside_acres, shore_layout_fingerprint
from ..tree_capture.foreground_assets import FENCE_FORMS, SUFFIX
from ..tree_capture.overlay import check_words
from .live_assets import FIELD_GRASS_ARCHIVE, terrain_catalog
from .overlay import insert, verify_inputs


GRID_ACCESS = {
    0x11FE020: 0xB900FA7F,  # The field job holds its current map here.
    0x1267460: 0xB0021068,  # Resolve the active field grid.
    0x12674D0: 0x91445808,
    0x12674D4: 0x91314100,
    0x120B044: 0xF94006E8,  # The primary cell array is at grid + 8.
    0x120B090: 0xF94006E8,
    0x120ADEC: 0x9B2A212B,  # Resolve the per-cell land attributes.
    0x120ADF0: 0x39403568,
    0x120ADF4: 0x370000C8,
}


def patch_grid_observer(source):
    return insert(source, 'nx_hook(c, NXB + 0x11fe020ull)', '    native_field_grid::observe(x19, c, x31, NXB);')


def cpp_field_catalog(romfs, catalog, expected_acres=None, roads=None):
    bcsv = romfs / 'Bcsv'
    selectors = defaultdict(list)
    for key, name in read_unit_models((bcsv / 'FieldLandMakingUnitModelParam.bcsv').read_bytes()).items():
        selectors[name].append(key)
    models = dict.fromkeys((section.archive, section.model) for section in catalog)
    entries = {}
    for index, (archive, model) in enumerate(models):
        name, _, variant = model.rpartition('_')
        if archive == FIELD_GRASS_ARCHIVE or name not in selectors or not variant.isdecimal():
            continue
        for selector in selectors[name]:
            key = selector << 16 | int(variant)
            if key in entries:
                raise ValueError(f'multiple authored terrain models resolve selector {key:#x}')
            entries[key] = index, archive == 'FldUnitRiver'
    if not entries:
        raise ValueError('no field map selectors resolved to the native terrain catalog')

    paths = sorted((int(k), entry['mesh']) for k, entry in (roads or {}).get('entries', {}).items())
    acres = 'std::nullopt' if expected_acres is None else (
        'native_field_grid::Acres{' + ', '.join(map(str, expected_acres)) + '}')
    return '\n'.join((
        f'inline constexpr std::optional<native_field_grid::Acres> field_expected_acres = {acres};',
        'inline constexpr FieldModel field_models[] = {',
        *(f'    {{{key:#x}u, &terrain_models[{index}], {str(river).lower()}}},'
          for key, (index, river) in sorted(entries.items())),
        '};',
        f'inline constexpr std::array<FieldRoad, {len(paths)}> field_road_models{{{{',
        *(f'    {{{key:#x}u, {mesh}u}},' for key, mesh in paths),
        '}};',
        '',
    ))


def cpp_fence_snow_catalog(romfs, fences):
    entries = []
    for base in fences:
        if not base.startswith('Fence') or not base.isidentifier() or not base.isascii():
            raise ValueError(f'invalid fence model {base!r}')
        winter = 'FenceIkegakiSnow' if base == 'FenceIkegaki' else base
        path = romfs / 'Model' / (winter + SUFFIX)
        file = _Bfres(_resource_member(path, 'output.bfres'))
        models = set(file.model_names())
        forms = 0
        for i, form in enumerate(FENCE_FORMS):
            name = f'{base}_{form}'
            if name in models and any(section.material == 'mWinterSnow' for section in file.sections(name)):
                forms |= 1 << i
        entries.append(f'    {{"{base}", "{winter}", {forms:#x}u}},')
    return '\n'.join((
        'struct FenceSnowModel { std::string_view model, archive; unsigned forms; };',
        'inline constexpr FenceSnowModel fence_snow_models[] = {',
        *entries,
        '};',
        'static_assert(std::size(fence_snow_models) == std::size(native_foreground_live::fence_models));',
        '',
    ))


def patch_fence_snow_observer(source):
    marker = 'x30 = NXB + 0x10c99c0ull;'
    if source.count(marker) != 1:
        raise ValueError('expected the evaluated fence snow climate decision')
    after = source.index('\n', source.index(marker))
    return '#include "fence_snow_live.h"\n' + source[:after] + '\n    native_fence_snow::observe(x0);' + source[after:]


def install(exefs, analysis, generated, overlay, romfs, device_save, metadata):
    verify_inputs(exefs, analysis)
    check_words(analysis, GRID_ACCESS.items())
    shoreline = metadata.get('shoreline_fingerprint')
    expected_acres = None
    if shoreline is not None:
        if device_save is None:
            raise ValueError('a catalog with a prebuilt shoreline requires --live-field-from')
        expected_acres = read_outside_acres(device_save)
        if shoreline != shore_layout_fingerprint(expected_acres):
            raise ValueError('the copied save’s exterior acres differ from the catalog shoreline')
    catalog = terrain_catalog(romfs, river_bed=metadata.get('river_bed', False),
                              field_grass=bool(metadata.get('field_grass_meshes')),
                              waterfalls=bool(metadata.get('waterfall_meshes')))
    (overlay / 'live_field_map_catalog.h').write_text(
        cpp_field_catalog(romfs, catalog, expected_acres, metadata.get('road_models')), encoding='ascii')
    for name in ('field_grid.h', 'live_field_terrain.h'):
        (overlay / name).write_bytes(Path(__file__).with_name(name).read_bytes())
    unit = 'code_393.cpp'
    source = patch_grid_observer((generated / unit).read_text(encoding='utf-8'))
    output = overlay / unit
    output.write_text('#include "field_grid.h"\n' + source, encoding='utf-8')
    mapping_file = overlay / 'mapping.json'
    mapping = json.loads(mapping_file.read_text(encoding='utf-8'))
    mapping[unit] = str(output)
    if fences := metadata.get('foreground', {}).get('fences'):
        check_words(analysis, ((0x10c99bc, 0x97e30519), (0x10c99c0, 0xf948aa68), (0x10c9a24, 0x1a9f17e2)))
        (overlay / 'live_fence_snow_catalog.h').write_text(cpp_fence_snow_catalog(romfs, fences), encoding='ascii')
        header = Path(__file__).parents[1] / 'tree_capture/fence_snow_live.h'
        (overlay / header.name).write_bytes(header.read_bytes())
        unit = 'code_366.cpp'
        original = Path(mapping.get(unit, generated / unit))
        source = original.read_text(encoding='utf-8')
        if 'native_fence_snow::observe(x0);' not in source:
            source = patch_fence_snow_observer(source)
        output = overlay / unit
        output.write_text(source, encoding='utf-8')
        mapping[unit] = str(output)
    mapping_file.write_text(json.dumps(mapping, indent=2) + '\n', encoding='utf-8')
