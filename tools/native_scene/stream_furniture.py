"""Decode requested furniture and equipment from the local game archives."""
from argparse import ArgumentParser
from dataclasses import replace
from hashlib import file_digest, sha256
import json
from pathlib import Path
from struct import pack
import re
from tempfile import NamedTemporaryFile

from tools.maxwell.bntx import find_textures

from .albedo import load_albedo
from .particle_assets import decode_reaction
from .house_capture.stream_house import decode as decode_house
from .model_capture.materials import LOCALIZED_SIGN_ALBEDOS
from .model_capture.room_assets import MODEL_NAME, SUFFIX, _append_models
from .model_capture.villagers import attachment_remake, outfit_maps, section as decode_villager_section
from .bfres_geometry import _Bfres, _resource_member
from .player_capture.equipment_assets import (
    CUSTOM_SHIRT, CUSTOM_SHIRT_TEXTURE, DESIGN_SIZE, MATERIAL, append_worn_resource, bind_root_meshes,
    load_held_tool_asset, load_worn_model,
)
from .player_capture.item_asset import item_asset_name
from .player_capture.stream_face import decode as decode_face
from .player_capture.stream_hair import decode as decode_hair
from .player_capture.stream_socks import decode as decode_socks
from .player_capture.stream_face import decode_detail, decode_face_paint, decode_skin
from .snapshot import Instance, Scene, Texture, write_snapshot
from .terrain_material.stream_road import decode as decode_road
from .terrain_material.stream_road import decode_design as decode_ground_design
from .tree_capture.canopy import _assignments, _dictionary_names, render_info

IDENTITY = (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1)
CACHE_SCHEMA = b'ACNH rigid furniture v5\0'
WORN_RESOURCE_PREFIXES = {'cap': 'Cap', 'accessory': 'Accessory', 'shoes': 'Shoes', 'bag': 'Bag'}
ISLAND_FLAG_SKELETONS = {'StrcOfficeA01': 12, 'StrcAirPortA00Deck': 11}
DESIGN_EASEL = 'FtrMydesignEasel'
SOCK_DISPLAYS = {'FtrHangerSocks', 'FtrTorsoSocks', 'FtrTorsoSocksBandage'}


def write_pose(path, bindings, attachment):
    temporary = None
    try:
        with NamedTemporaryFile(dir=path.parent, prefix=path.name + '.', delete=False) as output:
            temporary = Path(output.name)
            output.write(pack('<Ii', len(bindings), attachment))
            for bone, inverse in bindings:
                output.write(pack('<I12f', bone, *inverse))
        temporary.replace(path)
    finally:
        if temporary is not None:
            temporary.unlink(missing_ok=True)


def remake_matches(path, texture_name, expected):
    for texture in find_textures(str(path)):
        if texture.name != texture_name:
            continue
        data = texture.tiled()
        actual = 14695981039346656037
        for value in data:
            actual = ((actual ^ value) * 1099511628211) & 0xffffffffffffffff
        return actual == expected
    return False


def decode(romfs, untiler, cache, archive, model, body, fabric, bones, body_digest=0, fabric_digest=0, *, field=False):
    families = ('Strc', 'Bridge', 'Slope', 'Plaza', 'EvtobjBbs', 'EvtobjLamp', 'EvtobjHarvest', 'Idr') if field else ('Ftr',)
    if not all(MODEL_NAME.fullmatch(name) and name.startswith(families) for name in (archive, model)):
        raise ValueError('expected a local authored model and archive')
    if not 1 <= bones <= 256:
        raise ValueError('invalid furniture skeleton')
    owner = (romfs / 'Model').resolve()

    def local(name):
        path = (owner / (name + SUFFIX)).resolve()
        if path.parent != owner:
            raise ValueError('furniture archive is outside the local Model directory')
        return path

    def selected_remake(kind, witnessed, expected):
        prefix = archive + 'Re' + kind
        pattern = re.escape(prefix) + r'[0-9]+'
        texture = f'mRe{kind}_Alb'
        if witnessed and not re.fullmatch(pattern, witnessed):
            raise ValueError(f'invalid active {kind} archive')
        if not expected:
            return witnessed
        if witnessed and remake_matches(local(witnessed), texture, expected):
            return witnessed
        if remake_matches(local(archive), texture, expected):
            return ''
        matches = [name for path in sorted(owner.glob(prefix + '*' + SUFFIX))
                   if re.fullmatch(pattern, name := path.name.removesuffix(SUFFIX))
                   and remake_matches(local(name), texture, expected)]
        if len(matches) != 1:
            raise ValueError(f'expected one authored {kind} archive matching the live binding for {model}')
        return matches[0]

    body = selected_remake('Body', body, body_digest)
    fabric = selected_remake('Fabric', fabric, fabric_digest)
    variants = tuple(filter(None, (body, fabric)))
    identity = (archive, model, variants, bones) + (('field',) if field else ())
    animated = bones > 1
    schema = b'ACNH posed furniture v3\0' if animated else CACHE_SCHEMA
    if field:
        schema = b'ACNH live field model v4\0'
    digest = sha256(schema + repr(identity).encode('ascii'))
    for name in (archive, *variants):
        with local(name).open('rb') as source:
            digest.update(file_digest(source, 'sha256').digest())
    if field:
        candidates = sorted(owner.glob(archive+'_*'+SUFFIX))
        shared = ('IdrShareTexture',) if archive.startswith('Idr') else ('BridgeShareTexture', 'StrcShareTexture')
        candidates.extend(local(name) for name in shared)
        for path in candidates:
            if path.resolve().parent == owner and path.is_file():
                with path.open('rb') as source:
                    digest.update(file_digest(source, 'sha256').digest())
    cache.mkdir(parents=True, exist_ok=True)
    scene_path = cache / (digest.hexdigest() + '.nxs')
    report_path = scene_path.with_suffix('.json')
    pose_path = scene_path.with_suffix('.pose')
    if scene_path.is_file() and report_path.is_file() and (not animated or pose_path.is_file()):
        print(f'live asset disk hit {model} body={body or "-"} fabric={fabric or "-"}', flush=True)
        return scene_path
    scene = Scene(1, 1, IDENTITY, (), ())
    scene, report = _append_models(scene, {model: bones}, (), romfs, untiler, set(variants),
                                   furniture_archive=archive, field=field, skin=animated)
    if model not in report['entries']:
        raise ValueError(f'no supported sections for {model}: {report["skipped"]}')
    entry = report['entries'][model]
    if not field and any('omitted' in section for section in entry['sections']):
        raise ValueError(f'incomplete material support for {model}: {entry["sections"]}')
    for variant in variants:
        if not any(any(source and source[0] == variant for source in (section['color'], section['opacity']))
                   for section in entry['sections']):
            raise ValueError(f'no authored material uses reported remake {variant}')
    bindings = entry.get('bindings', ())
    instances = tuple(Instance(index, (1, 1, 1, 1), IDENTITY[:12], 0 if mesh.joint_count else None)
                      for index, mesh in enumerate(scene.meshes))
    write_snapshot(scene_path, replace(scene, instances=instances, bone_palette=(IDENTITY[:12],) * len(bindings)))
    if animated:
        write_pose(pose_path, bindings, -1 if bindings else 0)
    report_path.write_text(json.dumps({'archive': archive, 'model': model, 'body': body,
                                      'fabric': fabric, 'sections': entry['sections'],
                                      'source_bones': bones, 'joint_count': len(bindings)}, indent=2)+'\n')
    print(f'live asset decoded {model} body={body or "-"} fabric={fabric or "-"} meshes={len(scene.meshes)}', flush=True)
    return scene_path


def decode_room_surface(romfs, untiler, cache, model, finish, bones, shape):
    if (not MODEL_NAME.fullmatch(model) or not model.startswith('RoomMdl') or
            not 1 <= bones <= 256 or not 0 <= shape <= 255 or
            (finish and (not MODEL_NAME.fullmatch(finish) or not finish.startswith('RoomTex')))):
        raise ValueError('invalid live room surface')
    model_dir = (romfs / 'Model').resolve()
    digest = sha256(b'ACNH live room surface v1\0' + repr((model, finish, bones, shape)).encode('ascii'))
    for resource in (model, 'RoomTexShareTexture', *([finish] if finish else [])):
        path = (model_dir / (resource + SUFFIX)).resolve()
        if path.parent != model_dir:
            raise ValueError('room archive is outside the local Model directory')
        with path.open('rb') as source:
            digest.update(file_digest(source, 'sha256').digest())
    cache.mkdir(parents=True, exist_ok=True)
    path = cache / (digest.hexdigest() + '.nxs')
    pose_path = path.with_suffix('.pose')
    if path.is_file() and (bones == 1 or pose_path.is_file()):
        print(f'live room surface disk hit {model} shape={shape} finish={finish or "-"}', flush=True)
        return path

    scene, report = _append_models(Scene(1, 1, IDENTITY, (), ()), {model: bones}, (), romfs, untiler,
                                   {finish} if finish else set(), skin=bones > 1,
                                   furniture_archive=model, room_shape=shape)
    if len(scene.meshes) != 1:
        raise ValueError(f'no supported room surface {model} shape {shape}: {report["skipped"]}')
    entry = report['entries'][model]
    section, = entry['sections']
    color = section['color']
    if finish and (not color or color[0] != finish):
        raise ValueError(f'{finish} does not supply the authored material of room surface {model} shape {shape}')
    bindings = entry.get('bindings', ())
    instance = Instance(0, (1, 1, 1, 1), IDENTITY[:12], 0 if bindings else None)
    write_snapshot(path, replace(scene, instances=(instance,), bone_palette=(IDENTITY[:12],) * len(bindings)))
    if bones > 1:
        write_pose(pose_path, bindings, -1 if bindings else 0)
    print(f'live room surface decoded {model} shape={shape} finish={finish or "-"}', flush=True)
    return path


def decode_localized_sign(romfs, untiler, cache, archive, model, witnessed, bones, shape, fingerprint):
    if (archive != model or not model.startswith('Strc') or not MODEL_NAME.fullmatch(model) or
            not 0 <= shape <= 255 or not 1 <= bones <= 256 or not fingerprint):
        raise ValueError('invalid localized sign request')
    directory = (romfs / 'Model').resolve()

    def resource(name):
        path = (directory / (name + SUFFIX)).resolve()
        if path.parent != directory:
            raise ValueError('localized sign archive is outside the local Model directory')
        return path

    geometry = resource(model)
    asset = _Bfres(_resource_member(geometry, 'output.bfres'))
    record = asset.model(model)
    sections = asset.sections(model)
    if shape >= len(sections):
        raise ValueError('localized sign shape differs from its archive')
    section = sections[shape]
    refs = asset.material_textures(record, asset.u64(record + 40) + 96 * shape, section.material)
    albedos = tuple(ref for ref in refs if ref in LOCALIZED_SIGN_ALBEDOS)
    if len(albedos) != 1:
        raise ValueError('the authored sign does not have a supported localized color slot')
    albedo, = albedos
    locale = re.compile(re.escape(model) + r'_[A-Z]{2}[a-z]{2}')
    if witnessed and not locale.fullmatch(witnessed):
        raise ValueError('the language archive belongs to a different structure')
    candidates = (witnessed,) if witnessed else sorted(
        path.name.removesuffix(SUFFIX) for path in directory.glob(model + '_????' + SUFFIX)
        if locale.fullmatch(path.name.removesuffix(SUFFIX)))
    choice = next((name for name in candidates if resource(name).is_file() and
                   remake_matches(resource(name), albedo, fingerprint)), None)
    if not choice:
        raise ValueError('no authored language texture matches the active sign')
    texture = resource(choice)
    key = sha256(b'ACNH live localized sign v1\0' + repr((model, choice, bones, shape)).encode('ascii'))
    for source in (geometry, texture):
        with source.open('rb') as stream:
            key.update(file_digest(stream, 'sha256').digest())
    cache.mkdir(parents=True, exist_ok=True)
    path = cache / (key.hexdigest() + '.nxs')
    pose = path.with_suffix('.pose')
    if path.is_file() and (bones == 1 or pose.is_file()):
        print(f'live localized sign disk hit {model} shape={shape} archive={choice}', flush=True)
        return path
    color = load_albedo(texture, albedo, untiler)
    scene, report = _append_models(Scene(1, 1, IDENTITY, (), ()), {model: bones}, (), romfs, untiler, (),
                                   skin=bones > 1, furniture_archive=model, field=True, room_shape=shape,
                                   color_overrides={(model, albedo): color})
    if len(scene.meshes) != 1:
        raise ValueError(f'could not decode the authored sign: {report["skipped"]}')
    bindings = report['entries'][model].get('bindings', ())
    instance = Instance(0, (1, 1, 1, 1), IDENTITY[:12], 0 if bindings else None)
    write_snapshot(path, replace(scene, instances=(instance,), bone_palette=(IDENTITY[:12],) * len(bindings)))
    if bones > 1:
        write_pose(pose, bindings, -1 if bindings else 0)
    print(f'live localized sign decoded {model} shape={shape} archive={choice}', flush=True)
    return path


def decode_held_tool(romfs, untiler, cache, resource, model, bones, item, mask, remakes):
    if not re.fullmatch(r'[0-9a-f]{4}', mask) or not int(mask, 16):
        raise ValueError('invalid evaluated held tool shape mask')
    shapes = int(mask, 16)
    directory = (romfs / 'Model').resolve()
    archive = (directory / (resource + SUFFIX)).resolve()
    if archive.parent != directory:
        raise ValueError('held tool archive is outside the local Model directory')
    key = sha256(b'ACNH live held tool v1\0' + repr((resource, model, bones, shapes)).encode('ascii'))
    variants = set()
    for role, fingerprint in zip(('mReBody', 'mReFabric'), remakes, strict=True):
        if fingerprint:
            variant, path, _ = attachment_remake(directory, resource, role, role + '_Alb', fingerprint)
            variants.add(variant)
            with path.open('rb') as source:
                key.update(file_digest(source, 'sha256').digest())
    with archive.open('rb') as source:
        key.update(file_digest(source, 'sha256').digest())
    cache.mkdir(parents=True, exist_ok=True)
    path = cache / (key.hexdigest() + '.nxs')
    pose_path = path.with_suffix('.pose')
    label = '+'.join(sorted(variants)) or resource
    if path.is_file() and pose_path.is_file():
        print(f'live tool disk hit {model} item={item} archive={label} shapes={mask}', flush=True)
        return path

    asset = _Bfres(_resource_member(archive, 'output.bfres'))
    names = set(asset.model_names())
    if names not in ({resource}, {'Main'}, {'Main', 'Sub'}) or model not in names:
        raise ValueError('held tool model does not match its live item')
    parts = asset.sections(model)
    if shapes >> len(parts):
        raise ValueError('evaluated tool shape mask exceeds its archive')
    selected = {part.name for index, part in enumerate(parts) if shapes & (1 << index)}
    scene, report = _append_models(Scene(1, 1, IDENTITY, (), ()), {model: bones}, (), romfs, untiler,
                                   variants, furniture_archive=resource, skin=True, shape_mask=shapes,
                                   require_identity_root=False)
    entry = report['entries'].get(model, {})
    decoded = {section['shape'] for section in entry.get('sections', ()) if 'omitted' not in section}
    if decoded != selected:
        raise ValueError(f'incomplete held tool {resource} materials or geometry: {sorted(selected - decoded)}')
    scene, bindings = bind_root_meshes(scene, tuple(entry.get('bindings', ())), 0)
    instances = tuple(Instance(index, (1, 1, 1, 1), IDENTITY[:12], 0 if mesh.joint_count else None)
                      for index, mesh in enumerate(scene.meshes))
    write_snapshot(path, replace(scene, instances=instances, bone_palette=(IDENTITY[:12],) * len(bindings)))
    write_pose(pose_path, bindings, -1 if bindings else 0)
    print(f'live tool decoded {model} item={item} archive={label} joints={len(bindings)} shapes={mask}', flush=True)
    return path


def decode_equipment(romfs, untiler, cache, category, model, bones, item, color_bits='', remakes=(0, 0), *, design=None):
    if not MODEL_NAME.fullmatch(model) or not 0 <= item <= 0xffff or (not item and design is None) or not 0 < bones <= 46:
        raise ValueError('invalid live equipment model, item or joint count')
    if design is not None and ((category, model, bones) != ('tops', CUSTOM_SHIRT, 18) or
                               len(design) != DESIGN_SIZE**2 * 4):
        raise ValueError('invalid live custom shirt inputs')
    resource = CUSTOM_SHIRT_TEXTURE if design is not None else item_asset_name(romfs, item)
    if category == 'Tool':
        if not resource.startswith('Tool'):
            raise ValueError('expected an authored held tool')
        if color_bits:
            return decode_held_tool(romfs, untiler, cache, resource, model, bones, item, color_bits, remakes)
        names = (resource, resource + 'ReBody0')
    elif category in WORN_RESOURCE_PREFIXES:
        if (resource != model or not resource.startswith(WORN_RESOURCE_PREFIXES[category]) or
                (category == 'accessory' and bones != 1)):
            raise ValueError('worn model differs from its equipped item or evaluated skeleton')
        names = (resource,)
    elif category in MATERIAL:
        names = (model, resource)
    else:
        raise ValueError('unsupported live equipment category')
    directory = (romfs / 'Model').resolve()
    if design is not None:
        digest = sha256(b'ACNH custom shirt v1\0' + design)
    elif category == 'cap':
        digest = sha256(b'ACNH headwear v1\0' + repr((resource, model, bones, item, color_bits)).encode('ascii'))
    else:
        digest = sha256(b'ACNH equipment v2\0' + repr((resource, model, bones, item, category)).encode('ascii'))
    for name in dict.fromkeys(names):
        path = (directory / (name + SUFFIX)).resolve()
        if path.parent != directory:
            raise ValueError('equipment archive is outside the local Model directory')
        if path.is_file():
            with path.open('rb') as source:
                digest.update(file_digest(source, 'sha256').digest())
    cache.mkdir(parents=True, exist_ok=True)
    scene_path = cache / (digest.hexdigest()+'.nxs')
    pose_path = scene_path.with_suffix('.pose')
    label = 'custom shirt' if design is not None else 'tool' if category == 'Tool' else 'clothing'
    if scene_path.is_file() and pose_path.is_file():
        print(f'live {label} disk hit {model} item={item}', flush=True)
        return scene_path
    scene = Scene(1, 1, IDENTITY, (), (), ())
    if category in WORN_RESOURCE_PREFIXES:
        scene, bindings = append_worn_resource(scene, romfs, untiler, model, bones,
                                               headwear=category == 'cap', color_bits=color_bits)
        attachment = -1 if bindings else 0
    else:
        if category == 'Tool':
            tool = load_held_tool_asset(romfs, untiler, item)
            if (tool.model, tool.bones) != (model, bones):
                raise ValueError('authored held tool differs from the evaluated model or skeleton')
            mesh, texture, bindings, attachment = tool.mesh, tool.texture, tool.bindings, tool.attachment
        else:
            mesh, texture, bindings, _ = load_worn_model(romfs, untiler, category, model, item, bones, design=design)
            attachment = -1 if bindings else 0
        scene = replace(scene, meshes=(mesh,), textures=(texture,))
    joints = len(bindings)
    palette = (IDENTITY[:12],) * joints
    instances = tuple(Instance(index, (1, 1, 1, 1), IDENTITY[:12], 0 if mesh.joint_count else None)
                      for index, mesh in enumerate(scene.meshes))
    write_snapshot(scene_path, replace(scene, instances=instances, bone_palette=palette))
    write_pose(pose_path, bindings, attachment)
    print(f'live {label} decoded {model} item={item} archive={resource} joints={joints}', flush=True)
    return scene_path


def decode_island_flag(romfs, untiler, cache, archive, shape, bones, design):
    if (ISLAND_FLAG_SKELETONS.get(archive) != bones or shape != 'FlagMain__mMyDesign' or
            len(design) != DESIGN_SIZE**2 * 4):
        raise ValueError('invalid island flag request')
    resource = romfs / 'Model' / (archive + SUFFIX)
    digest = sha256(b'ACNH island flag v1\0' + design)
    with resource.open('rb') as stream:
        digest.update(file_digest(stream, 'sha256').digest())
    cache.mkdir(parents=True, exist_ok=True)
    scene_path = cache / (digest.hexdigest() + '.nxs')
    pose_path = scene_path.with_suffix('.pose')
    if scene_path.is_file() and pose_path.is_file():
        print(f'live island flag disk hit archive={archive}', flush=True)
        return scene_path

    asset = _Bfres(_resource_member(resource, 'output.bfres'))
    model = asset.model(archive)
    shapes = asset.u64(model + 40)
    shape_address = asset.named_record(shapes, asset.u16(model + 106), 96, b'FSHP', shape)
    material = asset.u64(model + 56) + 168 * asset.u16(shape_address + 82)
    if asset.name(asset.u64(material + 8)) != 'mMyDesign' or not asset.data[shape_address + 90]:
        raise ValueError('expected the skinned flag material')
    color = Texture(DESIGN_SIZE, DESIGN_SIZE, design, clamp=True)
    scene, report = _append_models(Scene(1, 1, IDENTITY, (), ()), {archive: bones}, (), romfs, untiler, (),
                                   furniture_archive=archive, field=True, skin=True,
                                   shape_mask=1 << ((shape_address - shapes) // 96),
                                   color_overrides={(archive, 'mMyDesign_Alb'): color})
    entry = report['entries'].get(archive, {})
    bindings = entry.get('bindings', ())
    if len(scene.meshes) != 1 or not bindings or scene.meshes[0].joint_count != len(bindings):
        raise ValueError(f'incomplete flag geometry, material, or skin bindings: {report}')
    instance = Instance(0, (1, 1, 1, 1), IDENTITY[:12], 0)
    write_snapshot(scene_path, replace(scene, instances=(instance,), bone_palette=(IDENTITY[:12],) * len(bindings)))
    write_pose(pose_path, bindings, -1)
    print(f'live island flag decoded archive={archive} joints={len(bindings)}', flush=True)
    return scene_path


def decode_design_easel(romfs, untiler, cache, archive, model, bones, shapes, design):
    if ((archive, model, bones) != (DESIGN_EASEL, DESIGN_EASEL, 1) or shapes not in (2, 3) or
            len(design) != DESIGN_SIZE**2 * 4):
        raise ValueError('invalid placed easel design request')
    resource = romfs / 'Model' / (archive + SUFFIX)
    digest = sha256(b'ACNH placed easel v1\0' + bytes((shapes,)) + design)
    with resource.open('rb') as stream:
        digest.update(file_digest(stream, 'sha256').digest())
    cache.mkdir(parents=True, exist_ok=True)
    scene_path = cache / (digest.hexdigest() + '.nxs')
    if scene_path.is_file():
        print('live design easel disk hit', flush=True)
        return scene_path
    color = Texture(DESIGN_SIZE, DESIGN_SIZE, design, clamp=True)
    scene, report = _append_models(Scene(1, 1, IDENTITY, (), ()), {model: 1}, (), romfs, untiler, (),
                                   furniture_archive=archive, shape_mask=shapes,
                                   color_overrides={(archive, 'mReFabric_Alb'): color})
    entry = report['entries'].get(model, {})
    if (len(scene.meshes) != shapes.bit_count() or color not in scene.textures or
            any('omitted' in section for section in entry.get('sections', ()))):
        raise ValueError(f'incomplete easel geometry or material: {report}')
    instances = tuple(Instance(index, (1, 1, 1, 1), IDENTITY[:12]) for index in range(len(scene.meshes)))
    write_snapshot(scene_path, replace(scene, instances=instances))
    print(f'live design easel decoded meshes={len(scene.meshes)}', flush=True)
    return scene_path


def decode_clothing_display(romfs, untiler, cache, archive, model, bones, shapes, fingerprints, opened):
    if archive != model or not MODEL_NAME.fullmatch(model) or bones != 1 or not 0 < shapes <= 0xffffffff:
        raise ValueError('invalid clothing display request')
    if model in SOCK_DISPLAYS:
        material = 'mSocks'
    else:
        material = next((label for prefix, label in (('FurnitureTops', 'mTops'), ('FurnitureBottoms', 'mBottoms'),
                                                     ('Cap', 'mCap')) if model.startswith(prefix)), None)
    if material is None:
        raise ValueError('unknown clothing display model')
    albedo = material + '_Alb'
    opacity = material + '_OP' if material in ('mTops', 'mBottoms') else None
    directory = (romfs / 'Model').resolve()
    geometry = directory / (model + SUFFIX)
    if not fingerprints[0] or bool(fingerprints[1]) != bool(opacity):
        raise ValueError('the displayed garment lacks its evaluated texture bindings')
    if material == 'mCap':
        resource = model
        if not remake_matches(geometry, albedo, fingerprints[0]):
            raise ValueError('the cap archive differs from the display material binding')
    else:
        resource, _ = outfit_maps(directory, opened, albedo, opacity, fingerprints)
    digest = sha256(b'ACNH clothing display v1\0' + pack('<I', shapes))
    for path in dict.fromkeys((geometry, directory / (resource + SUFFIX))):
        with path.open('rb') as stream:
            digest.update(file_digest(stream, 'sha256').digest())
    cache.mkdir(parents=True, exist_ok=True)
    path = cache / (digest.hexdigest() + '.nxs')
    if path.is_file():
        print(f'live clothing display disk hit {model} archive={resource}', flush=True)
        return path

    asset = _Bfres(_resource_member(geometry, 'output.bfres'))
    record = asset.model(model)
    sections = asset.sections(model)
    active = [i for i, section in enumerate(sections) if shapes & 1 << i and section.material == material]
    if not active or shapes >> len(sections):
        raise ValueError('the authored display lacks the active garment sections')
    embedded_alpha = material == 'mSocks'
    for index in active:
        shape = asset.u64(record + 40) + 96 * index
        header = asset.u64(record + 56) + 168 * asset.u16(shape + 82)
        assignment = asset.u64(header + 32)
        shaders = _assignments(asset, asset.u64(assignment + 32), asset.u64(assignment + 40))
        options = _assignments(asset, asset.u64(assignment + 48), asset.u64(assignment + 56))
        textures = dict(zip(_dictionary_names(asset, asset.u64(header + 72)),
                            asset.material_textures(record, shape, material), strict=True))
        if (textures.get(shaders.get('_a0')) != albedo or options.get('albed_texcoord') != '0' or
                options.get('tex_coord0_uv') != '0' or opacity and textures.get(shaders.get('_op0')) != opacity):
            raise ValueError('unsupported display texture assignment')
        if embedded_alpha:
            state = {'gsys_render_state_mode': 'mask', 'gsys_render_state_display_face': 'both'}
            if (render_info(asset, header, state) != state or options.get('material_alpha') != '0' or
                    options.get('material_alpha_channel') != '3'):
                raise ValueError('unsupported displayed sock mask')
    sources = {albedo: resource}
    if opacity:
        sources[opacity] = resource
    scene, report = _append_models(Scene(1, 1, IDENTITY, (), ()), {model: bones}, (), romfs, untiler, (),
                                   furniture_archive=model, shape_mask=shapes, texture_archives=sources,
                                   albedo_masks=(albedo,) if embedded_alpha else ())
    if len(scene.meshes) != shapes.bit_count():
        raise ValueError(f'incomplete clothing display geometry or material: {report}')
    instances = tuple(Instance(i, (1, 1, 1, 1), IDENTITY[:12]) for i in range(len(scene.meshes)))
    write_snapshot(path, replace(scene, instances=instances))
    print(f'live clothing display decoded {model} archive={resource}', flush=True)
    return path


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--romfs', type=Path, required=True)
    parser.add_argument('--untiler', type=Path, required=True)
    parser.add_argument('--cache', type=Path, required=True)
    parser.add_argument('--result', type=Path, required=True)
    parser.add_argument('--item', type=int)
    parser.add_argument('--design', type=Path)
    parser.add_argument('--design-shapes', type=int)
    parser.add_argument('--ground-design', action='store_true')
    parser.add_argument('--face-paint', action='store_true')
    parser.add_argument('--reaction-particle', type=int)
    parser.add_argument('--face', type=int)
    parser.add_argument('--hair', type=int)
    parser.add_argument('--socks', type=int)
    parser.add_argument('--clothing-display', type=int)
    parser.add_argument('--skin', type=int)
    parser.add_argument('--resident-detail', type=int)
    parser.add_argument('--villager', type=int)
    parser.add_argument('--villager-outfit', type=int)
    parser.add_argument('--npc-attachment', type=int)
    parser.add_argument('--outfit-sources', type=Path)
    parser.add_argument('--road', type=int)
    parser.add_argument('--house', type=int)
    parser.add_argument('--room-surface', type=int)
    parser.add_argument('--localized-sign', type=int)
    parser.add_argument('--field', action='store_true')
    parser.add_argument('archive')
    parser.add_argument('model')
    parser.add_argument('body')
    parser.add_argument('fabric')
    parser.add_argument('bones', type=int)
    parser.add_argument('body_digest', type=int)
    parser.add_argument('fabric_digest', type=int)
    args = parser.parse_args()
    try:
        design = None
        if args.design is not None:
            with args.design.open('rb') as image:
                design = image.read(DESIGN_SIZE**2 * 4 + 1)
        if args.reaction_particle is not None:
            if args.archive != 'Park_Static':
                raise ValueError('unknown live reaction particle')
            scene_path = decode_reaction(args.romfs, args.untiler, args.cache, args.model, args.reaction_particle,
                                         args.body_digest)
        elif args.ground_design:
            if design is None:
                raise ValueError('expected live ground design pixels')
            scene_path = decode_ground_design(args.romfs, args.cache, args.archive, args.model, args.bones, design)
        elif args.face_paint:
            if design is None:
                raise ValueError('expected live face paint pixels')
            scene_path = decode_face_paint(args.romfs, args.cache, args.archive, args.model, args.bones, design)
        elif design is not None and args.design_shapes is not None:
            scene_path = decode_design_easel(args.romfs, args.untiler, args.cache, args.archive, args.model,
                                             args.bones, args.design_shapes, design)
        elif design is not None and args.item is None:
            scene_path = decode_island_flag(args.romfs, args.untiler, args.cache, args.archive, args.model, args.bones, design)
        elif args.house is not None:
            scene_path = decode_house(args.romfs, args.untiler, args.cache, args.model, args.house, args.bones)
        elif args.room_surface is not None:
            scene_path = decode_room_surface(args.romfs, args.untiler, args.cache, args.model,
                                             '' if args.body == '-' else args.body, args.bones, args.room_surface)
        elif args.localized_sign is not None:
            scene_path = decode_localized_sign(args.romfs, args.untiler, args.cache, args.archive, args.model,
                                               '' if args.body == '-' else args.body, args.bones,
                                               args.localized_sign, args.body_digest)
        elif args.road is not None:
            scene_path = decode_road(args.romfs, args.untiler, args.cache, args.road)
        elif args.face is not None:
            scene_path = decode_face(args.romfs, args.untiler, args.cache, args.model, args.face,
                                     args.body_digest, args.fabric_digest, opened_archive='' if args.body == '-' else args.body)
        elif args.hair is not None:
            scene_path, bindings, attachment = decode_hair(args.romfs, args.untiler, args.cache,
                                                          args.model, args.bones, args.hair, args.body,
                                                          '' if args.fabric == '-' else args.fabric)
            if bindings is not None:
                write_pose(scene_path.with_suffix('.pose'), bindings, attachment)
        elif args.socks is not None:
            scene_path = decode_socks(args.romfs, args.untiler, args.cache, args.socks)
        elif args.clothing_display is not None:
            opened = args.outfit_sources.read_text(encoding='ascii').splitlines() if args.outfit_sources else ()
            scene_path = decode_clothing_display(args.romfs, args.untiler, args.cache, args.archive, args.model,
                                                 args.bones, args.clothing_display,
                                                 (args.body_digest, args.fabric_digest), opened)
        elif args.skin is not None:
            scene_path = decode_skin(args.romfs, args.untiler, args.cache, args.skin)
        elif args.resident_detail is not None:
            scene_path = decode_detail(args.romfs, args.untiler, args.cache, args.model, args.resident_detail,
                                       args.body, '' if args.fabric == '-' else args.fabric)
        elif args.villager is not None or args.villager_outfit is not None or args.npc_attachment is not None:
            outfit = ()
            opened = ()
            if args.villager_outfit is not None:
                if args.outfit_sources is None:
                    raise ValueError('expected opened outfit texture archives')
                outfit = (args.body_digest, args.fabric_digest)
                opened = args.outfit_sources.read_text(encoding='ascii').splitlines()
            ordinal = args.villager_outfit if outfit else args.villager
            if args.npc_attachment is not None:
                ordinal = args.npc_attachment
            attachment_request = args.npc_attachment is not None
            expression = 0 if outfit or attachment_request else args.body_digest
            remake = args.body_digest if attachment_request else 0
            scene_path, decoded, attachment = decode_villager_section(args.romfs, args.untiler, args.cache, args.model,
                                                                       ordinal, args.bones, expression,
                                                                       outfit=outfit, opened=opened,
                                                                       npc_attachment=attachment_request, remake=remake)
            if decoded is not None:
                scene, bindings = decoded
                write_snapshot(scene_path, scene)
                write_pose(scene_path.with_suffix('.pose'), bindings, attachment)
        elif args.item is not None:
            scene_path = decode_equipment(args.romfs, args.untiler, args.cache, args.archive, args.model, args.bones,
                                          args.item, '' if args.body == '-' else args.body,
                                          (args.body_digest, args.fabric_digest), design=design)
        else:
            scene_path = decode(args.romfs, args.untiler, args.cache, args.archive, args.model,
                                args.body if args.body != '-' else '', args.fabric if args.fabric != '-' else '',
                                args.bones, args.body_digest, args.fabric_digest, field=args.field)
        args.result.write_text(scene_path.stem + '\n', encoding='ascii')
    except (OSError, ValueError) as error:
        parser.exit(1, f'live asset rejected {args.model}: {error}\n')


if __name__ == '__main__':
    main()
