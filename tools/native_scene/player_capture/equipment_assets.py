"""Compile authored equipment matched to a resident's observed model and item."""
from dataclasses import dataclass, replace
from struct import unpack_from

from tools.maxwell.bntx import find_textures

from ..albedo import load_albedo
from ..bfres_geometry import GeometryError, _Bfres, _resource_member
from ..house_capture.shell import _rigid_geometry
from ..model_capture.room_assets import _append_models
from ..model_capture.skin import IDENTITY, matrix_bindings, vertex_influences
from ..snapshot import Mesh, SkinInfluence, Texture
from ..tree_capture.canopy import _assignments, _dictionary_names, _render_state, _untile_base, render_info
from .item_asset import item_asset_name
from .stream_hair import linear_hair_color, tint_hair_albedo
from .tops import pack_opacity


MATERIAL = {'cap': 'mCap', 'tops': 'mTops', 'bottoms': 'mBottoms'}
CUSTOM_SHIRT = 'PlayerTopsTopYshirtsmydesignN'
CUSTOM_SHIRT_TEXTURE = 'TopsTexTopYshirtsmydesignNNormal'
DESIGN_SIZE = 32
STANDARD_HELD_TOOLS = (
    773, 775, 776, 777, 778, 779, 2099, 2100, 2376, 2377, 2379, 2615, 2822, 3068,
    3082, 3083, 3084, 4703, 5784, 5856,
)


@dataclass(frozen=True)
class HeldTool:
    mesh: Mesh
    texture: Texture
    model: str
    shape: str
    bones: int
    bindings: tuple
    attachment: int


def load_held_tool_asset(romfs, untiler, item_id):
    """Resolve the tool body, its base color and its authored skeleton bindings."""
    resource = item_asset_name(romfs, item_id)
    if not resource.startswith('Tool'):
        raise ValueError('expected a held tool item resource')
    archive = romfs / 'Model' / f'{resource}.Nin_NX_NVN.zs'
    asset = _Bfres(_resource_member(archive, 'output.bfres'))
    names = set(asset.model_names())
    if names == {resource}:
        name = resource
    elif names in ({'Main'}, {'Main', 'Sub'}):
        # Main is the held body. A separate Sub model can be owned by a child actor.
        name = 'Main'
    else:
        raise GeometryError('unsupported held tool model assembly')
    model = asset.model(name)
    skeleton = asset.u64(model + 24)
    asset.extent(skeleton, 64, 'tool skeleton')
    bone_count = asset.u16(skeleton + 56)
    sections = asset.sections(name)
    if len(sections) != 1 or sections[0].mesh_count != 1 or sections[0].material not in ('mTool', 'mMain', 'mReBody'):
        raise GeometryError('expected one supported tool body section')
    section, = sections
    shape = asset.named_record(asset.u64(model + 40), asset.u16(model + 106), 96, b'FSHP', section.name)
    material = asset.u64(model + 56) + 168 * asset.u16(shape + 82)
    if render_info(asset, material, ('gsys_render_state_mode',)).get('gsys_render_state_mode') != 'opaque':
        raise GeometryError('unsupported tool body material')
    if asset.data[skeleton:skeleton + 4] != b'FSKL' or not 0 < bone_count <= 46:
        raise GeometryError('unsupported held tool skeleton')
    geometry = asset.decode(name, section.name, 0, with_texcoords=True)
    color = f'{section.material}_Alb'
    if color not in geometry.texture_names:
        raise GeometryError('tool geometry does not reference its authored albedo')
    color_archive = archive.with_name(f'{resource}ReBody0.Nin_NX_NVN.zs') if section.material == 'mReBody' else archive
    texture = load_albedo(color_archive, color, untiler)
    if asset.data[shape + 90]:
        bindings = matrix_bindings(asset, skeleton)
        if len(bindings) > 30:
            raise GeometryError('held tool skin exceeds the supported palette size')
        skin = vertex_influences(asset, shape, len(bindings))
        mesh = Mesh(geometry.positions, geometry.indices, geometry.texcoords, 0, skin=skin, joint_count=len(bindings))
        return HeldTool(mesh, texture, name, section.name, bone_count, bindings, -1)
    bone = asset.u16(shape + 84)
    if bone >= bone_count:
        raise GeometryError('unsupported rigid tool attachment')
    mesh = Mesh(geometry.positions, geometry.indices, geometry.texcoords, 0)
    return HeldTool(mesh, texture, name, section.name, bone_count, (), bone)


def load_equipment_asset(equipment, romfs, untiler):
    """Return an equipment mesh, local material, and its authored matrix bindings."""
    if equipment.kind not in MATERIAL or equipment.slot is None or equipment.item_words is None:
        raise ValueError('equipment requires a supported category and an observed slot and item')
    item_id, variant = equipment.item_words
    if variant or not 0 < item_id <= 0xffff:
        raise ValueError('equipment catalog supports the item’s base variant')
    part, = equipment.assembly.parts
    if len(part.bones) != part.bone_count:
        raise ValueError('equipment requires a complete observed skeleton')

    if equipment.kind == 'cap' and (part.bone_count != 1 or part.bones[0] != equipment.assembly.world):
        raise ValueError('cap model or world transform differs from its equipment assembly')
    return load_worn_model(romfs, untiler, equipment.kind, part.name, item_id, part.bone_count)


def headwear_albedos(asset, archive, name, sections, untiler, color_bits):
    if any(section.material == 'mCapHairSkin' for section in sections):
        raise GeometryError('unsupported headwear scalp material')
    shaded = {section.material for section in sections if section.material in ('mCapHair', 'mCap1')}
    if not shaded:
        return {}
    textures = {texture.name: texture for texture in find_textures(str(archive))}
    color = linear_hair_color(color_bits)
    model = asset.model(name)
    overrides = {}
    for section in sections:
        if section.material not in shaded:
            continue
        shape = asset.named_record(asset.u64(model + 40), asset.u16(model + 106), 96, b'FSHP', section.name)
        material = asset.u64(model + 56) + 168 * asset.u16(shape + 82)
        assignment = asset.u64(material + 32)
        aliases = _assignments(asset, asset.u64(assignment + 32), asset.u64(assignment + 40))
        options = _assignments(asset, asset.u64(assignment + 48), asset.u64(assignment + 56))
        refs = dict(zip(_dictionary_names(asset, asset.u64(material + 72)),
                        asset.material_textures(model, shape, section.material), strict=True))
        albedo = refs.get(aliases.get('_a0'))
        if (albedo != section.material + '_AlbGry' or albedo not in textures or
                options.get('material_diffuse_color') != '201' or options.get('albed_texcoord') != '0'):
            raise GeometryError(f'unsupported headwear hair shader for {section.material}')
        if (name, albedo) not in overrides:
            overrides[name, albedo] = tint_hair_albedo(textures[albedo], untiler, color)
    return overrides


def append_worn_resource(scene, romfs, untiler, name, bone_count, *, headwear=False, color_bits=''):
    """Load the sections and skin bindings of an item with its own model archive."""
    archive = romfs / 'Model' / f'{name}.Nin_NX_NVN.zs'
    asset = _Bfres(_resource_member(archive, 'output.bfres'))
    shapes = asset.sections(name)
    if not shapes or any(section.mesh_count != 1 for section in shapes):
        raise GeometryError(f'expected one mesh per section of {name}')
    overrides = headwear_albedos(asset, archive, name, shapes, untiler, color_bits) if headwear else None
    first = len(scene.meshes)
    scene, report = _append_models(scene, {name: bone_count}, (), romfs, untiler, (),
                                   furniture_archive=name, skin=bone_count > 1, color_overrides=overrides)
    entry = report['entries'].get(name, {})
    sections = {section['shape'] for section in entry.get('sections', ()) if 'omitted' not in section}
    if sections != {shape.name for shape in shapes}:
        raise GeometryError(f'incomplete worn materials or geometry for {name}')
    return bind_root_meshes(scene, tuple(entry.get('bindings', ())), first)


def bind_root_meshes(scene, bindings, first):
    if bindings and any(not mesh.joint_count for mesh in scene.meshes[first:]):
        root = (0, IDENTITY)
        if root not in bindings:
            if len(bindings) >= 256:
                raise GeometryError('no remaining matrix slot for a root-attached wearable section')
            bindings += (root,)
        rigid = SkinInfluence((bindings.index(root), 0, 0, 0), (255, 0, 0, 0))
        sections = tuple(replace(mesh, skin=mesh.skin or (rigid,) * len(mesh.positions), joint_count=len(bindings))
                         for mesh in scene.meshes[first:])
        scene = replace(scene, meshes=scene.meshes[:first] + sections)
    return scene, bindings


def load_worn_model(romfs, untiler, kind, name, item_id, bone_count, *, design=None):
    """Decode the supported garment identified by the live model and item."""
    material = MATERIAL[kind]
    directory = romfs / 'Model'
    if design is not None and ((kind, name) != ('tops', CUSTOM_SHIRT) or len(design) != DESIGN_SIZE**2 * 4):
        raise GeometryError('unsupported live design and garment combination')
    resource = CUSTOM_SHIRT_TEXTURE if design is not None else item_asset_name(romfs, item_id)
    archive = directory / f'{name}.Nin_NX_NVN.zs'
    maps = directory / f'{resource}.Nin_NX_NVN.zs'
    color = material + '_Alb'
    if kind == 'cap':
        if resource != name or bone_count != 1:
            raise ValueError('cap model differs from its equipped item')
        shape, geometry = _rigid_geometry(archive, name, material)
        if color not in geometry.texture_names:
            raise GeometryError('cap does not reference an authored color map')
        mesh = Mesh(geometry.positions, geometry.indices, geometry.texcoords, 0)
        return mesh, load_albedo(maps, color, untiler), (), shape

    asset = _Bfres(_resource_member(archive, 'output.bfres'))
    model = asset.model(name)
    skeleton = asset.u64(model + 24)
    bindings = matrix_bindings(asset, skeleton)
    if asset.u16(skeleton + 56) != bone_count or len(bindings) > 30 or bone_count > 46:
        raise GeometryError('equipment skeleton differs from the observed or supported layout')
    section, = (s for s in asset.sections(name) if s.material == material)
    if section.mesh_count != 1:
        raise GeometryError('expected one equipment mesh section')
    shape = asset.named_record(asset.u64(model + 40), asset.u16(model + 106), 96, b'FSHP', section.name)
    state_offset = asset.u64(model + 56) + 168 * asset.u16(shape + 82)
    state = _render_state(asset, state_offset)
    assign = asset.u64(state_offset + 32)
    asset.extent(assign, 64, 'clothing shader assignment')
    shader_samplers = _assignments(asset, asset.u64(assign + 32), asset.u64(assign + 40))
    options = _assignments(asset, asset.u64(assign + 48), asset.u64(assign + 56))
    samplers = _dictionary_names(asset, asset.u64(state_offset + 72))
    references = asset.material_textures(model, shape, material)
    textures = dict(zip(samplers, references, strict=True))
    opacity = material + '_OP'
    mapping = {'albed_texcoord': '0', 'opacity_texcoord': '0', 'tex_coord0_uv': '0'}
    if design is not None:
        mapping.update(albed_texcoord='1', tex_coord1_uv='0', tex_coord1_mtx='1')
        parameters, values = asset.u64(state_offset + 80), asset.u64(state_offset + 96)
        for i in range(asset.u16(state_offset + 158)):
            parameter = parameters + 32 * i
            if asset.name(asset.u64(parameter + 8)) == 'tex_srt1':
                value_type, size, offset = unpack_from('<BBH', asset.data, parameter + 16)
                if ((value_type, size) != (30, 24) or
                        unpack_from('<6f', asset.data, values + offset) != (0, 1, 1, 0, 0, 0)):
                    raise GeometryError('unsupported custom shirt texture transform')
                break
        else:
            raise GeometryError('missing custom shirt texture transform')
    if (textures.get(shader_samplers.get('_a0')) != color or textures.get(shader_samplers.get('_op0')) != opacity or
            any(options.get(key) != value for key, value in mapping.items()) or
            state['gsys_render_state_mode'] != 'mask' or state['gsys_alpha_test_func'] != 'gequal'):
        raise GeometryError('unsupported clothing material or UV assignment')
    mask, = (tex for tex in find_textures(str(maps)) if tex.name == opacity and tex.format == 0x1d01)
    from PIL import Image

    if design is None:
        base = load_albedo(maps, color, untiler)
        rgb = Image.frombytes('RGBA', (base.width, base.height), base.rgba)
    else:
        rgb = Image.frombytes('RGBA', (DESIGN_SIZE, DESIGN_SIZE), design)
    texture = pack_opacity(rgb, _untile_base(mask, untiler))
    geometry = asset.decode(name, section.name, 0, with_texcoords=True)
    influences = vertex_influences(asset, shape, len(bindings))
    mesh = Mesh(geometry.positions, geometry.indices, geometry.texcoords, 0, state['gsys_alpha_test_value'],
                skin=influences, joint_count=len(bindings))
    return mesh, texture, bindings, section.name
