"""Prepare authored mature-oak geometry and its optional base-color lookup."""
from dataclasses import replace
from pathlib import Path
from struct import unpack_from

from tools.maxwell.bntx import find_textures, parse_bntx

from ..bfres_geometry import GeometryError, _Bfres, _resource_member
from ..model_capture.asset_recipe import PLACEHOLDER_TEXTURE, section_geometry
from ..snapshot import FoliageTextures, Mesh, Texture
from .canopy import _assignments, _dictionary_names, _untile_base, load_canopy_preview, read_canopy
from .foreground_assets import SUFFIX, foreground_material, sections
from .selection import read_trunk, tree_labels


def _graded_meshes(trunk_asset, trunk, bark, canopy_archive, untiler):
    leaves = tuple(item for item in read_canopy(canopy_archive) if item.geometry is not None)
    if not leaves:
        raise GeometryError('expected a nonempty mature oak canopy')
    canopy_asset = _Bfres(_resource_member(canopy_archive, 'output.bfres'))
    meshes, textures, slots = [], [], {}

    def texture(asset, name, spec, gradient=False):
        key = id(asset), name
        if key in slots:
            return slots[key]
        bntx = asset.data.find(b'BNTX\0\0\0\0')
        if bntx < 0:
            raise GeometryError('expected an embedded oak texture table')
        table = bntx + asset.u64(bntx + 0x28)
        matches = [(index, entry) for index, entry in enumerate(parse_bntx(asset.data, bntx)) if entry.name == name]
        if len(matches) != 1:
            raise GeometryError(f'expected one authored oak texture {name!r}')
        index, source = matches[0]
        info = bntx + asset.u64(table + index * 8)
        swizzle = asset.data[info+0x58:info+0x5c]
        expected_swizzle = b'\x02\x03\x04\x01' if gradient else b'\x02\x02\x02\x02'
        if (source.format, source.width, source.height, source.levels) != spec or swizzle != expected_swizzle:
            raise GeometryError(f'unsupported oak texture format or channels for {name!r}')
        image = _untile_base(source, untiler).convert('RGBA')
        slots[key] = len(textures)
        textures.append(Texture(image.width, image.height, image.tobytes(), srgb=gradient, clamp=gradient, repeat_v=gradient))
        return slots[key]

    def verify_material(asset, shape_name, expected):
        model = asset.model('PltTreeOak4')
        shape = asset.named_record(asset.u64(model + 40), asset.u16(model + 106), 96, b'FSHP', shape_name)
        material = asset.u64(model + 56) + 168 * asset.u16(shape + 82)
        assignment = asset.u64(material + 32)
        aliases = _assignments(asset, asset.u64(assignment + 32), asset.u64(assignment + 40))
        names = _dictionary_names(asset, asset.u64(material + 72))
        table = asset.u64(material + 64)
        asset.extent(table, len(names) * 32, 'oak sampler table')
        for role, wrap in expected:
            index = names.index(aliases[role])
            u, v, w, _, _, _, filters = unpack_from('<6BH', asset.data, table + index * 32)
            if (u, v, w) != wrap or filters != 0x6a:
                raise GeometryError('unsupported authored oak sampling state')

    gray_role = ('_a0', (0, 0, 2))
    gradient_role = ('_ex0', (2, 0, 2))
    grade_name = 'mPltTreeOakTrunkColor_Grd'
    verify_material(trunk_asset, trunk[0], (gray_role, gradient_role))
    gray_id = texture(trunk_asset, bark, (0x1d01, 256, 128, 9))
    grade_id = texture(trunk_asset, grade_name, (0x0b06, 128, 48, 1), gradient=True)
    trunk_shape = trunk[1]
    meshes.append(Mesh(trunk_shape.positions, trunk_shape.indices, trunk_shape.texcoords,
                       foliage=FoliageTextures(gray_id, grade_id)))
    for section in leaves:
        if section.color_gradient != 'mPltTreeOakLeafColor_Grd':
            raise GeometryError('unexpected mature oak canopy gradient')
        verify_material(canopy_asset, section.name, (gray_role, gradient_role, ('_op0', (0, 0, 2))))
        gray_id = texture(canopy_asset, section.grayscale_albedo, (0x1d01, 128, 128, 8))
        grade_id = texture(canopy_asset, section.color_gradient, (0x0b06, 256, 48, 1), gradient=True)
        mask_id = texture(canopy_asset, section.opacity, (0x1d01, 256, 256, 9))
        geometry = section.geometry
        meshes.append(Mesh(geometry.positions, geometry.indices, geometry.texcoords, alpha_cutoff=section.alpha_cutoff,
                           foliage=FoliageTextures(gray_id, grade_id, mask_id)))
    return tuple(meshes), tuple(textures), dict(sections=[item.name for item in leaves],
                                                rgb_policy='per-tree authored base-level oak grade')


def load_oak_catalog(game_root: Path, canopy_archive: Path, untiler: Path, *, graded=False):
    """Return trunk followed by authored nonempty canopy meshes and local textures."""
    if tree_labels(game_root).get(60000) != 'PltTreeOak4':
        raise ValueError('mature-oak foreground item lacks the expected authored identity')
    source, section, geometry = read_trunk(game_root, 'PltTreeOak4')
    asset = _Bfres(_resource_member(source, 'output.bfres'))
    model = asset.model('PltTreeOak4')
    shape = asset.named_record(asset.u64(model + 40), asset.u16(model + 106), 96, b'FSHP', section.name)
    material = asset.u64(model + 56) + 168 * asset.u16(shape + 82)
    shader = asset.u64(material + 32)
    samplers = _assignments(asset, asset.u64(shader + 32), asset.u64(shader + 40))
    options = _assignments(asset, asset.u64(shader + 48), asset.u64(shader + 56))
    names = _dictionary_names(asset, asset.u64(material + 72))
    bindings = dict(zip(names, geometry.texture_names, strict=True))
    bark = 'mPltTreeOakTrunk_AlbGry'
    if (bindings.get(samplers.get('_a0')) != bark or options.get('albed_texcoord') != '0' or
            options.get('tex_coord0_uv') != '0'):
        raise GeometryError('unexpected oak trunk albedo binding')
    report = dict(model='PltTreeOak4', trunk=section.name, bark_map=bark, bark_triangles=len(geometry.indices) // 3)
    if graded:
        if bindings.get(samplers.get('_ex0')) != 'mPltTreeOakTrunkColor_Grd':
            raise GeometryError('unexpected oak trunk grade binding')
        meshes, textures, canopy = _graded_meshes(asset, (section.name, geometry), bark, canopy_archive, untiler)
        return meshes, textures, dict(report, bark_policy='authored base-level oak grade', canopy=canopy, graded=True)
    textures = [t for t in find_textures(str(source)) if t.name == bark]
    if len(textures) != 1 or (textures[0].format, textures[0].width,
                              textures[0].height, textures[0].levels) != (0x1D01, 256, 128, 9):
        raise ValueError('unexpected oak trunk grayscale mip layout')
    image = _untile_base(textures[0], untiler).convert('RGBA')
    trunk = Mesh(geometry.positions, geometry.indices, geometry.texcoords, 0)
    leaves, maps, canopy = load_canopy_preview(canopy_archive, untiler)
    return ((trunk, *(replace(mesh, texture=mesh.texture + 1) for mesh in leaves)),
            (Texture(image.width, image.height, image.tobytes()), *maps),
            dict(report, bark_policy='authored grayscale base mip, neutral color', canopy=canopy))



def append_oak_catalog(scene, game_root: Path, canopy_archive: Path, untiler: Path, *, graded=False):
    """Append the immutable oak catalog, preserving all existing mesh and texture slots."""
    meshes, textures, report = load_oak_catalog(game_root, canopy_archive, untiler, graded=graded)
    first_mesh = len(scene.meshes)
    first_texture = len(scene.textures)
    def offset(mesh):
        if mesh.foliage is None:
            return replace(mesh, texture=first_texture + mesh.texture)
        gray, gradient, mask = mesh.foliage.gray, mesh.foliage.gradient, mesh.foliage.opacity
        return replace(mesh, foliage=FoliageTextures(first_texture + gray, first_texture + gradient,
                                                    first_texture + mask if mask is not None else None))

    meshes = tuple(map(offset, meshes))
    scene = replace(scene, meshes=(*scene.meshes, *meshes), textures=(*scene.textures, *textures))
    return scene, dict(report, first_mesh=first_mesh, mesh_count=len(meshes))


def append_streamed_oak_catalog(scene, game_root: Path):
    """Reserve the original tree's material sections for on-demand ROMFS loading."""
    archive, name = 'PltTreeOak', 'PltTreeOak4'
    if tree_labels(game_root).get(60000) != name:
        raise ValueError('mature-oak foreground item lacks the expected authored identity')
    asset = _Bfres(_resource_member(game_root / 'Model' / (archive + SUFFIX), 'output.bfres'))
    model = asset.model(name)
    bntx = asset.data.find(b'BNTX\0\0\0\0')
    if bntx < 0:
        raise GeometryError('expected an embedded oak texture table')
    maps = {entry.name: entry for entry in parse_bntx(asset.data, bntx)}

    materials = ('mPltTreeOakTrunk', 'mTreeOakLeaf', 'mTreeOakLeafBack')
    chosen = {}
    for section, shape, material, assign in sections(asset, name):
        if section.material not in materials:
            continue
        if section.material in chosen:
            raise GeometryError('duplicate authored mature oak material section')
        textures = foreground_material(asset, model, section, shape, material, assign, maps)
        if textures is None:
            raise GeometryError(f'unsupported mature oak material {section.material}')
        color, opacity, gradient, cutoff, channel = textures
        masked = section.material != materials[0]
        if gradient is None or bool(opacity) != masked or channel is not None:
            raise GeometryError(f'unexpected mature oak texture roles for {section.material}')
        chosen[section.material] = section.name, shape, color, opacity, gradient, cutoff
    if chosen.keys() != set(materials):
        raise GeometryError('expected trunk and both original canopy sections')

    first_mesh, gray_slot = len(scene.meshes), len(scene.textures)
    grade_slot = gray_slot + 1
    # The frame still carries per-tree foliage rows before the original textures are loaded.
    placeholders = PLACEHOLDER_TEXTURE, replace(PLACEHOLDER_TEXTURE, srgb=True, clamp=True, repeat_v=True)
    meshes, recipes = [], {}
    for offset, material in enumerate(materials):
        shape_name, shape, color, opacity, gradient, cutoff = chosen[material]
        positions, indices, uv, _ = section_geometry(asset, name, shape_name, shape, True, True)
        foliage = FoliageTextures(gray_slot, grade_slot, gray_slot if opacity else None)
        meshes.append(Mesh(positions, indices, uv, alpha_cutoff=cutoff, foliage=foliage))
        recipes[first_mesh + offset] = dict(
            archive=archive, model=name, shape=shape_name, foreground=True, joints=0, blend=False,
            color=(archive, color), opacity=(archive, opacity) if opacity else None,
            gradient=(archive, gradient), cutoff=cutoff)
    scene = replace(scene, meshes=(*scene.meshes, *meshes), textures=(*scene.textures, *placeholders))
    return scene, dict(first_mesh=first_mesh, mesh_count=len(meshes)), recipes
