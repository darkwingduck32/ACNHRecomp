"""Build authored rigid foreground meshes shared by every placed instance."""
from dataclasses import replace
from struct import unpack_from

from tools.maxwell.bntx import parse_bntx

from ..albedo import load_albedo
from ..bfres_geometry import GeometryError, _Bfres, _resource_member
from ..snapshot import FoliageTextures, Mesh, Texture
from .canopy import _assignments, _dictionary_names, _untile_base, render_info
from .selection import _ROOT, foreground_labels


SUFFIX = '.Nin_NX_NVN.zs'
RENDER_FIELDS = ('gsys_render_state_mode', 'gsys_render_state_blend_mode',
                 'gsys_depth_test_enable', 'gsys_depth_test_write',
                 'gsys_alpha_test_func', 'gsys_alpha_test_value')


def sections(asset, name, *, include_skin=False, include_attachments=False):
    model = asset.model(name)
    skeleton = asset.u64(model + 24)
    asset.extent(skeleton, 64, 'foreground skeleton')
    if asset.data[skeleton:skeleton + 4] != b'FSKL' or not asset.u16(skeleton + 56):
        raise GeometryError('missing foreground root skeleton')
    root = asset.u64(skeleton + 16)
    asset.extent(root, 96, 'foreground root bone')
    if asset.u16(root + 48) != 0xffff or unpack_from('<10f', asset.data, root + 56) != _ROOT:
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


def append_foreground_catalog(scene, romfs, untiler, *, keep_mature_oak=True):
    from PIL import Image

    labels = foreground_labels(romfs)
    candidates = {name.casefold(): item_id for item_id, name in labels.items()
                  if name.startswith(('Plt', 'Stone', 'Fence')) and (not keep_mature_oak or item_id != 60000)}
    textures = list(scene.textures)
    meshes = list(scene.meshes)
    entries = {}
    skipped = {}
    archives = sorted({path for pattern in ('Plt*', 'Stone*', 'Fence*')
                       for path in (romfs / 'Model').glob(pattern + SUFFIX)
                       if not path.name.removesuffix(SUFFIX).endswith(('Anim', 'Snow', 'Sakura'))})
    for path in archives:
        try:
            asset = _Bfres(_resource_member(path, 'output.bfres'))
        except GeometryError:
            continue
        matching = sorted(name for name in asset.model_names() if name.casefold() in candidates)
        bntx = asset.data.find(b'BNTX\0\0\0\0')
        if not matching or bntx < 0:
            continue
        source = {entry.name: entry for entry in parse_bntx(asset.data, bntx)}
        slots = {}

        def add(name, *, gradient=False, mask=None):
            key = name, gradient, mask
            if key not in slots:
                if source[name].format == 0x1a06:
                    albedo = load_albedo(path, name, untiler)
                    image = Image.frombytes('RGBA', (albedo.width, albedo.height), albedo.rgba)
                else:
                    image = _untile_base(source[name], untiler).convert('RGBA')
                if mask:
                    opacity = _untile_base(source[mask], untiler).convert('L')
                    image = image.resize(opacity.size, Image.Resampling.BILINEAR)
                    image.putalpha(opacity)
                slots[key] = len(textures)
                textures.append(Texture(image.width, image.height, image.tobytes(),
                                        srgb=gradient, clamp=gradient, repeat_v=gradient))
            return slots[key]

        for name in matching:
            item_id = candidates[name.casefold()]
            if item_id in entries:
                raise GeometryError(f'multiple authored foreground models for {name!r}')
            first_mesh = len(meshes)
            graded = []
            omitted = []
            try:
                for section, shape, material, assign in sections(asset, name):
                    state = render_info(asset, material, RENDER_FIELDS)
                    options = _assignments(asset, asset.u64(assign + 48), asset.u64(assign + 56))
                    aliases = _assignments(asset, asset.u64(assign + 32), asset.u64(assign + 40))
                    refs = asset.material_textures(asset.model(name), shape, section.material)
                    bindings = dict(zip(_dictionary_names(asset, asset.u64(material + 72)), refs, strict=True))
                    color, opacity, gradient = (bindings.get(aliases.get(role)) for role in ('_a0', '_op0', '_ex0'))
                    cutoff = state.get('gsys_alpha_test_value') if opacity else None
                    if (color not in source or options.get('albed_texcoord') != '0' or
                            options.get('tex_coord0_uv') != '0' or
                            state.get('gsys_render_state_mode') not in ('opaque', 'mask') or
                            any(state.get(key) != 'true' for key in ('gsys_depth_test_enable', 'gsys_depth_test_write')) or
                            (opacity and (opacity not in source or options.get('opacity_texcoord') != '0' or
                                          cutoff != 0.5 or state.get('gsys_alpha_test_func') != 'gequal'))):
                        omitted.append(section.name)
                        continue
                    geometry = asset.decode(name, section.name, 0, with_texcoords=True)
                    use_grade = (gradient in source and source[color].format == 0x1d01 and
                                 source[gradient].format == 0x0b06)
                    if use_grade:
                        foliage = FoliageTextures(add(color), add(gradient, gradient=True),
                                                  add(opacity) if opacity else None)
                        mesh = Mesh(geometry.positions, geometry.indices, geometry.texcoords,
                                    alpha_cutoff=cutoff, foliage=foliage)
                    else:
                        mesh = Mesh(geometry.positions, geometry.indices, geometry.texcoords,
                                    add(color, mask=opacity), cutoff)
                    graded.append(use_grade)
                    meshes.append(mesh)
            except (GeometryError, ValueError) as error:
                omitted.append(str(error))
            if graded:
                entries[item_id] = dict(name=name, archive=path.name, first_mesh=first_mesh,
                                        graded=graded, omitted_sections=omitted)
            else:
                skipped[name] = omitted or ['no supported rigid sections']
    if not entries:
        raise ValueError('no authored rigid foreground objects were decoded')
    return replace(scene, meshes=tuple(meshes), textures=tuple(textures)), dict(
        first_mesh=len(scene.meshes), mesh_count=len(meshes) - len(scene.meshes), entries=entries, skipped=skipped)


def cpp_catalog(report):
    lines = ['inline constexpr ObjectMesh foreground_meshes[] = {']
    for item_id, entry in sorted(report['entries'].items()):
        for offset, graded in enumerate(entry['graded']):
            lines.append(f'    {{{item_id}, {entry["first_mesh"] + offset}, {str(graded).lower()}}},')
    lines.extend(('};', ''))
    return '\n'.join(lines)
