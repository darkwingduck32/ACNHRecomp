"""Build authored rigid foreground meshes shared by every placed instance."""
from collections import defaultdict
from dataclasses import replace
from struct import unpack_from

from tools.maxwell.bntx import parse_bntx

from ..albedo import decode_albedo
from ..bfres_geometry import GeometryError, _Bfres, _resource_member
from ..snapshot import FoliageTextures, Mesh, Texture
from ..model_capture.asset_recipe import PLACEHOLDER_TEXTURE, section_geometry
from .canopy import _assignments, _dictionary_names, _untile_base, render_info
from .selection import _ROOT, foreground_parameters


SUFFIX = '.Nin_NX_NVN.zs'
RENDER_FIELDS = ('gsys_render_state_mode', 'gsys_render_state_blend_mode',
                 'gsys_depth_test_enable', 'gsys_depth_test_write',
                 'gsys_alpha_test_func', 'gsys_alpha_test_value')
FENCE_FORMS = 'ABCDGH'
# FgMainParam's harvest-item column supplies these attached fruit item IDs.
HANGING_FRUIT = {
    2213: 'UnitIconPltFruitApple',
    2214: 'UnitIconPltFruitOrange',
    2285: 'UnitIconPltFruitPear',
    2286: 'UnitIconPltFruitPeach',
    2287: 'UnitIconPltFruitCherry',
}


def sections(asset, name, *, include_skin=False, include_attachments=False, require_identity_root=True):
    model = asset.model(name)
    skeleton = asset.u64(model + 24)
    asset.extent(skeleton, 64, 'foreground skeleton')
    if asset.data[skeleton:skeleton + 4] != b'FSKL' or not asset.u16(skeleton + 56):
        raise GeometryError('missing foreground root skeleton')
    root = asset.u64(skeleton + 16)
    asset.extent(root, 96, 'foreground root bone')
    if asset.u16(root + 48) != 0xffff or (require_identity_root and unpack_from('<10f', asset.data, root + 56) != _ROOT):
        raise GeometryError('foreground model requires a rigid identity root')
    for section in asset.sections(name):
        shape = asset.named_record(asset.u64(model + 40), asset.u16(model + 106), 96, b'FSHP', section.name)
        if (not section.mesh_count or (asset.u16(shape + 84) and not include_attachments) or
                (asset.data[shape + 90] and not include_skin)):
            continue
        mesh = asset.u64(shape + 24)
        asset.extent(mesh, 56, 'foreground mesh')
        if not asset.u32(mesh + 44):
            continue
        material = asset.u64(model + 56) + 168 * asset.u16(shape + 82)
        assign = asset.u64(material + 32)
        if not assign or not asset.u64(assign + 40) or not asset.u64(assign + 56):
            continue
        yield section, shape, material, assign


def decode_foreground_texture(source, untiler, *, gradient=False, mask=None, channel=None):
    from PIL import Image

    if source.format in (0x1a01, 0x1a06, 0x2006):
        albedo = decode_albedo(source, untiler)
        image = Image.frombytes('RGBA', (albedo.width, albedo.height), albedo.rgba)
    else:
        image = _untile_base(source, untiler).convert('RGBA')
    if channel:
        image = image.getchannel(channel).convert('RGBA')
    if mask:
        opacity = _untile_base(mask, untiler).convert('L')
        image = image.resize(opacity.size, Image.Resampling.BILINEAR)
        image.putalpha(opacity)
    return Texture(image.width, image.height, image.tobytes(), srgb=gradient, clamp=gradient, repeat_v=gradient)


def foreground_material(asset, model, section, shape, material, assignment, textures, *, fence=False):
    state = render_info(asset, material, RENDER_FIELDS)
    options = _assignments(asset, asset.u64(assignment + 48), asset.u64(assignment + 56))
    aliases = _assignments(asset, asset.u64(assignment + 32), asset.u64(assignment + 40))
    refs = asset.material_textures(model, shape, section.material)
    bindings = dict(zip(_dictionary_names(asset, asset.u64(material + 72)), refs, strict=True))
    color, opacity, gradient = (bindings.get(aliases.get(role)) for role in ('_a0', '_op0', '_ex0'))
    channel = None
    if fence and color is None:
        # Paintable wooden fences use the blue Mix channel as the atlas U coordinate.
        lookup = {'material_diffuse_color': '0', 'enable_tev0_color': '1', 'enable_tev0_texture': '1',
                  'tev_tev0_texture_select': '5', 'tev_tev0_texture_u_select': '2',
                  'tev_tev0_texture_u_select_channel': '2', 'tev_tev0_texture_v_select': '305'}
        if all(options.get(key) == value for key, value in lookup.items()):
            mix = bindings.get(aliases.get('_s0'))
            paint = bindings.get(aliases.get('_ex1'))
            if (mix in textures and textures[mix].format == 0x1a01 and
                    paint in textures and textures[paint].format == 0x0b06):
                color, gradient, channel = mix, paint, 'B'
    cutoff = state.get('gsys_alpha_test_value') if opacity else None
    if (color not in textures or options.get('albed_texcoord') != '0' or
            options.get('tex_coord0_uv') != '0' or state.get('gsys_render_state_mode') not in ('opaque', 'mask') or
            any(state.get(key) != 'true' for key in ('gsys_depth_test_enable', 'gsys_depth_test_write')) or
            (opacity and (opacity not in textures or options.get('opacity_texcoord') != '0' or
                          cutoff != 0.5 or state.get('gsys_alpha_test_func') != 'gequal'))):
        return None
    use_grade = (gradient in textures and (textures[color].format == 0x1d01 or channel is not None) and
                 textures[gradient].format == 0x0b06)
    return color, opacity, gradient if use_grade else None, cutoff, channel


def append_foreground_catalog(scene, romfs, untiler, *, keep_mature_oak=True, stream=False, hanging_fruit=False):
    parameters = foreground_parameters(romfs)
    candidates = defaultdict(list)
    for item, (label, model, _) in parameters.items():
        if label.startswith(('Plt', 'Stone', 'Fence')) and (not keep_mature_oak or item != 60000):
            # Flower labels encode color and growth stage. The authored model is shared by its colors.
            name = model if stream and label.startswith('PltFlw') and model.startswith('PltFlw') else label
            if stream and label.startswith('PltVgt') and model.startswith('PltVgt'):
                # Mature vegetables have separate authored models for each harvest yield.
                models = (f'{model}Lv{level}' for level in range(1, 4)) if model.endswith('3') else (model,)
                for variant in models:
                    candidates[variant.casefold()].append(item)
                continue
            candidates[name.casefold()].append(item)
    textures = list(scene.textures)
    meshes = list(scene.meshes)
    entries = {}
    crops = defaultdict(list)
    crop_soil = None
    skipped = {}
    recipes = {}
    archives = sorted({path for pattern in ('Plt*', 'Stone*', 'Fence*')
                       for path in (romfs / 'Model').glob(pattern + SUFFIX)
                       if not path.name.removesuffix(SUFFIX).endswith(('Anim', 'Snow', 'Sakura'))})
    for path in archives:
        try:
            asset = _Bfres(_resource_member(path, 'output.bfres'))
        except GeometryError:
            continue
        archive = path.name.removesuffix(SUFFIX)
        soil = stream and archive == 'PltVgtSoil'
        matching = sorted(name for name in asset.model_names() if name.casefold() in candidates or (soil and name == archive))
        bntx = asset.data.find(b'BNTX\0\0\0\0')
        if not matching or bntx < 0:
            continue
        source = {entry.name: entry for entry in parse_bntx(asset.data, bntx)}
        slots = {}
        flower = stream and archive.startswith('PltFlw')
        crop = stream and archive.startswith('PltVgt')

        def add(name, *, gradient=False, mask=None):
            key = name, gradient, mask
            if key not in slots:
                if stream:
                    texture = replace(PLACEHOLDER_TEXTURE, srgb=gradient, clamp=gradient, repeat_v=gradient)
                else:
                    texture = decode_foreground_texture(source[name], untiler, gradient=gradient,
                                                        mask=source[mask] if mask else None)
                slots[key] = len(textures)
                textures.append(texture)
            return slots[key]

        for name in matching:
            model = asset.model(name)
            item_ids = candidates[name.casefold()]
            if any(item_id in entries for item_id in item_ids):
                raise GeometryError(f'multiple authored foreground models for {name!r}')
            first_mesh = len(meshes)
            graded = []
            petal_heights = []
            omitted = []
            try:
                for section, shape, material, assign in sections(asset, name):
                    textures_used = foreground_material(asset, model, section, shape, material, assign, source)
                    if textures_used is None:
                        omitted.append(section.name)
                        continue
                    color, opacity, gradient, cutoff, _ = textures_used
                    positions, indices, uv, _ = section_geometry(asset, name, section.name, shape, True, stream)
                    if gradient:
                        foliage = FoliageTextures(add(color), add(gradient, gradient=True),
                                                  add(opacity) if opacity else None)
                        mesh = Mesh(positions, indices, uv,
                                    alpha_cutoff=cutoff, foliage=foliage)
                    else:
                        mesh = Mesh(positions, indices, uv,
                                    add(color, mask=opacity), cutoff)
                    graded.append(bool(gradient))
                    if flower:
                        # Petals select the item's palette. The stem shader uses calendar grading.
                        options = _assignments(asset, asset.u64(assign + 48), asset.u64(assign + 56))
                        petal = gradient and options.get('tev_tev3_texture_v_select') == '305'
                        petal_heights.append(source[gradient].height if petal else 0)
                    if stream:
                        recipes[len(meshes)] = dict(archive=archive, model=name, shape=section.name, foreground=True,
                                                     color=(archive, color), opacity=(archive, opacity) if opacity else None,
                                                     gradient=(archive, gradient) if gradient else None, cutoff=cutoff,
                                                     blend=False, joints=0)
                    meshes.append(mesh)
            except (GeometryError, ValueError) as error:
                omitted.append(str(error))
            if graded:
                entry = dict(name=name, archive=path.name, first_mesh=first_mesh, graded=graded,
                             omitted_sections=omitted)
                if soil and graded == [True] and not omitted:
                    crop_soil = first_mesh
                for item_id in item_ids:
                    if flower:
                        palette = parameters[item_id][2]
                        if any(height and palette >= height for height in petal_heights):
                            raise GeometryError(f'flower palette {palette} lies outside {name!r}')
                        rows = [(palette + 0.5) / height if height else None for height in petal_heights]
                        entries[item_id] = dict(entry, planted_flower=True, petal_rows=rows)
                    elif crop:
                        crops[item_id].append(entry)
                    else:
                        entries[item_id] = entry
            else:
                skipped[name] = omitted or ['no supported rigid sections']
    if not entries:
        raise ValueError('no authored rigid foreground objects were decoded')
    if stream and hanging_fruit:
        _append_hanging_fruit(romfs, meshes, textures, entries, recipes)
    fences = _append_fence_recipes(romfs, meshes, textures, recipes) if stream else {}
    report = dict(first_mesh=len(scene.meshes), mesh_count=len(meshes) - len(scene.meshes), entries=entries, skipped=skipped)
    if stream:
        report['recipes'] = recipes
        report['fences'] = fences
        if crops:
            report['crops'] = dict(crops)
            report['crop_soil'] = crop_soil
    return replace(scene, meshes=tuple(meshes), textures=tuple(textures)), report


def _append_hanging_fruit(romfs, meshes, textures, entries, recipes):
    texture_index = len(textures)
    textures.append(PLACEHOLDER_TEXTURE)
    for item, model in HANGING_FRUIT.items():
        path = romfs / 'Model' / (model + SUFFIX)
        asset = _Bfres(_resource_member(path, 'output.bfres'))
        bntx = asset.data.find(b'BNTX\0\0\0\0')
        if bntx < 0:
            raise GeometryError(f'missing hanging fruit texture table for {model}')
        maps = {texture.name: texture for texture in parse_bntx(asset.data, bntx)}
        material_sections = list(sections(asset, model))
        if len(material_sections) != 1:
            raise GeometryError(f'expected one rigid hanging fruit section for {model}')
        section, shape, material, assign = material_sections[0]
        textures_used = foreground_material(asset, asset.model(model), section, shape, material, assign, maps)
        if textures_used is None or any(value is not None for value in textures_used[1:]):
            raise GeometryError(f'expected an opaque hanging fruit material for {model}')
        color = textures_used[0]
        positions, indices, uv, _ = section_geometry(asset, model, section.name, shape, True, True)
        slot = len(meshes)
        entries[item] = dict(name=model, archive=path.name, first_mesh=slot, graded=[False],
                             hanging_fruit=model, omitted_sections=[])
        meshes.append(Mesh(positions, indices, uv, texture_index))
        recipes[slot] = dict(archive=model, model=model, shape=section.name, foreground=True,
                             color=(model, color), cutoff=None, blend=False, joints=0)


def _append_fence_recipes(romfs, meshes, textures, recipes):
    items = {}
    for item, (label, model, palette) in foreground_parameters(romfs).items():
        if label.startswith('Fence') and model.startswith('Fence'):
            items.setdefault(model, []).append((item, palette))
    report = {}
    plain = len(textures)
    textures.extend((PLACEHOLDER_TEXTURE, replace(PLACEHOLDER_TEXTURE, srgb=True, clamp=True, repeat_v=True)))
    for archive, variants in sorted(items.items()):
        path = romfs / 'Model' / (archive + SUFFIX)
        if not path.is_file():
            continue
        try:
            asset = _Bfres(_resource_member(path, 'output.bfres'))
            bntx = asset.data.find(b'BNTX\0\0\0\0')
            names = set(asset.model_names())
            if bntx < 0 or any(f'{archive}_{form}' not in names for form in FENCE_FORMS):
                continue
            maps = {entry.name: entry for entry in parse_bntx(asset.data, bntx)}
            forms = []
            paint_height = 0
            for form in FENCE_FORMS:
                name = f'{archive}_{form}'
                model = asset.model(name)
                parts = []
                for section, shape, material, assign in sections(asset, name):
                    if section.material == 'mWinterSnow':
                        continue
                    maps_used = foreground_material(asset, model, section, shape, material, assign, maps, fence=True)
                    if maps_used is None:
                        raise GeometryError(f'unsupported fence section {section.name}')
                    color, opacity, gradient, cutoff, channel = maps_used
                    positions, indices, uv, _ = section_geometry(asset, name, section.name, shape, True, True)
                    if channel:
                        paint_height = maps[gradient].height
                    foliage = FoliageTextures(plain, plain+1, plain if opacity else None) if gradient else None
                    mesh = Mesh(positions, indices, uv, None if foliage else plain, cutoff, foliage=foliage)
                    recipe = dict(archive=archive, model=name, shape=section.name, foreground=True,
                                  color=(archive, color), opacity=(archive, opacity) if opacity else None,
                                  gradient=(archive, gradient) if gradient else None, cutoff=cutoff,
                                  channel=channel, blend=False, joints=0)
                    parts.append((mesh, recipe))
                if not parts:
                    raise GeometryError(f'no supported fence sections in {name}')
                forms.append(parts)
        except (OSError, ValueError):
            continue
        colors = {item: (palette + 0.5) / paint_height if paint_height else 0.5 for item, palette in variants
                  if not paint_height or palette < paint_height}
        if not colors:
            continue
        ranges = {}
        for form, parts in zip(FENCE_FORMS, forms, strict=True):
            ranges[form] = [(len(meshes) + i, mesh.foliage is not None) for i, (mesh, _) in enumerate(parts)]
            for mesh, recipe in parts:
                recipes[len(meshes)] = recipe
                meshes.append(mesh)
        report[archive] = dict(items=colors, forms=ranges)
    if not report:
        del textures[plain:]
    return report


def cpp_catalog(report):
    lines = ['inline constexpr ObjectMesh foreground_meshes[] = {']
    for item_id, entry in sorted(report['entries'].items()):
        for offset, graded in enumerate(entry['graded']):
            if 'hanging_fruit' in entry:
                binding = f', "{entry["hanging_fruit"]}"'
            elif entry.get('planted_flower'):
                binding = f', {{}}, "{entry["name"]}"'
                if (row := entry['petal_rows'][offset]) is not None:
                    binding += f', {row:.9f}f'
            else:
                binding = ''
            lines.append(f'    {{{item_id}, {entry["first_mesh"] + offset}, {str(graded).lower()}{binding}}},')
    lines.extend(('};', ''))
    if crops := report.get('crops'):
        soil = report.get('crop_soil')
        soil_mesh = 'UINT32_MAX' if soil is None else str(soil)
        lines.extend(('#define NX_LIVE_CROP_CATALOG', f'inline constexpr uint32_t crop_soil_mesh = {soil_mesh};',
                      'inline constexpr CropMesh crop_meshes[] = {'))
        for item, variants in sorted(crops.items()):
            for entry in variants:
                for offset, graded in enumerate(entry['graded']):
                    lines.append(f'    {{{item}, {entry["first_mesh"] + offset}, "{entry["name"]}", {str(graded).lower()}}},')
        lines.extend(('};', ''))
    if fences := report.get('fences'):
        lines.extend(('#define NX_LIVE_FENCE_CATALOG',
                      'struct FenceMesh { uint32_t mesh; bool graded; };',
                      'struct FenceItem { uint16_t item, model; float row; };',
                      'using FenceForms = std::array<std::pair<const FenceMesh*, size_t>, 6>;'))
        items = []
        for index, fence in enumerate(fences.values()):
            for item, row in fence['items'].items():
                items.append((item, index, row))
            for form, parts in fence['forms'].items():
                values = ', '.join(f'{{{mesh}u, {str(graded).lower()}}}' for mesh, graded in parts)
                lines.append(f'inline constexpr FenceMesh fence_{index}_{form}[] = {{{values}}};')
        lines.append('inline constexpr FenceForms fence_models[] = {')
        for index in range(len(fences)):
            refs = ', '.join(f'{{fence_{index}_{form}, std::size(fence_{index}_{form})}}' for form in FENCE_FORMS)
            lines.append(f'    {{{{{refs}}}}},')
        lines.extend(('};', 'inline constexpr FenceItem fence_items[] = {'))
        for item, index, row in sorted(items):
            lines.append(f'    {{{item}u, {index}u, {row:.9f}f}},')
        lines.extend(('};', ''))
    return '\n'.join(lines)
