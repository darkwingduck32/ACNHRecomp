"""Load actor sections and their evaluated material bindings."""
from hashlib import file_digest, sha256
import re

from tools.maxwell.bntx import find_textures, parse_bntx

from ..bfres_geometry import _Bfres, _resource_member
from ..tree_capture.canopy import _assignments, render_info
from ..tree_capture.foreground_assets import RENDER_FIELDS, SUFFIX
from .materials import alpha_blend_faces
from .skin import matrix_bindings
from .stream_world_assets import decode as decode_section


VILLAGER = re.compile(r'NpcNml[A-Z][a-z]{2}[0-9]{2}')
SPECIAL_NPC = re.compile(r'NpcSp[A-Z][a-z]{2}[A-Z]?')
NPC_BODY = re.compile(f'(?:{VILLAGER.pattern}|{SPECIAL_NPC.pattern})')
VILLAGER_OUTFIT = re.compile(r'NpcNmlTops[A-Z][a-z]{2}(?:Onepiece|Tshirts)[HLN]')
SPECIAL_OUTFIT = re.compile(r'NpcSp(Tops|Bottoms|Shoes)([A-Z][a-z]{2})[A-Z][A-Za-z0-9]*')
NPC_OUTFIT = re.compile(f'(?:{VILLAGER_OUTFIT.pattern}|{SPECIAL_OUTFIT.pattern})')
NPC_ATTACHMENT = re.compile(r'(?:Tool[A-Za-z0-9_]+|Cap[A-Za-z0-9_]{2,}|Accessory[A-Za-z0-9_]+)')
OUTFIT_ARCHIVE = re.compile(r'(?=.{1,63}$)(?:TopsTex|BottomsTex|SocksTex)[A-Za-z0-9_]+')


def packed_fingerprint(texture):
    digest = 14695981039346656037
    for byte in texture.tiled():
        digest = ((digest ^ byte) * 1099511628211) & 0xffffffffffffffff
    return digest


def outfit_maps(directory, opened, color, opacity, digests, *, model=None):
    """Match the bound color and cutout to a texture archive opened during play."""
    prefixes = {'mTops_Alb': 'TopsTex', 'mBottoms_Alb': 'BottomsTex', 'mSocks_Alb': 'SocksTex', 'mShoes_Alb': ''}
    prefix = prefixes.get(color)
    special = SPECIAL_OUTFIT.fullmatch(model) if model else None
    embedded = special is not None and special[1] == 'Shoes'
    if prefix is None or bool(opacity) != bool(digests[1]):
        raise ValueError('live outfit fingerprints differ from its authored texture slots')
    archives = (model,) if embedded else sorted(set(opened))
    for name in archives:
        if not embedded and not OUTFIT_ARCHIVE.fullmatch(name):
            raise ValueError('invalid live outfit texture archive name')
        if not name.startswith(prefix) or (special and not embedded and name[-5:-2] != special[2]):
            continue
        path = (directory / (name + SUFFIX)).resolve()
        if path.parent != directory:
            raise ValueError('outfit texture archive is outside the game Model directory')
        if not path.is_file():
            continue
        entries = tuple(find_textures(str(path)))
        for texture_name, digest in zip((color, opacity), digests, strict=True):
            if texture_name is None:
                continue
            matches = [entry for entry in entries if entry.name == texture_name]
            if len(matches) != 1 or packed_fingerprint(matches[0]) != digest:
                break
        else:
            return name, {path: entries}
    raise ValueError('no opened outfit archive matches the active albedo and opacity')


def active_albedo(asset, model, material, offset):
    if material not in ('mEye', 'mMouth'):
        raise ValueError('the expression does not belong to a villager face material')
    base = asset.data.find(b'BNTX\0\0\0\0', model)
    if base < 0:
        raise ValueError('the villager archive lacks the embedded textures')
    count = asset.u32(base + 0x24)
    table = base + asset.u64(base + 0x28)
    if not 0 < count <= 512:
        raise ValueError('invalid embedded villager texture count')
    asset.extent(table, 8 * count, 'villager texture table')
    entries = (base + asset.u64(table + 8 * index) for index in range(count))
    for position, texture in zip(entries, parse_bntx(asset.data, base), strict=True):
        if position == model + offset and re.fullmatch(rf'{material}_Alb\.[0-9]+', texture.name):
            return texture.name
    raise ValueError('the live face binding is outside the authored villager expression family')


def attachment_remake(directory, name, material, color, fingerprint):
    kind = {'mReBody': 'Body', 'mReFabric': 'Fabric'}.get(material)
    if kind is None or color != f'mRe{kind}_Alb':
        raise ValueError('unexpected attachment remake material')
    pattern = re.compile(re.escape(name) + f'Re{kind}[0-9]+')
    paths = [directory / (name + SUFFIX)]
    paths.extend(sorted(directory.glob(f'{name}Re{kind}*{SUFFIX}')))
    for path in paths:
        candidate = path.name.removesuffix(SUFFIX)
        if candidate != name and not pattern.fullmatch(candidate):
            continue
        if path.resolve().parent != directory:
            raise ValueError('attachment texture archive is outside the game Model directory')
        textures = tuple(find_textures(str(path)))
        matches = [texture for texture in textures if texture.name == color]
        if len(matches) == 1 and packed_fingerprint(matches[0]) == fingerprint:
            return candidate, path, textures
    raise ValueError('no authored attachment texture matches the active remake')


def section(romfs, untiler, cache, name, ordinal, bones, expression=0, *, outfit=(), opened=(),
            npc_attachment=False, remake=0):
    special = SPECIAL_NPC.fullmatch(name) is not None
    garment = SPECIAL_OUTFIT.fullmatch(name)
    model_pattern, schema = NPC_BODY, b'ACNH villager section v1\0'
    if outfit:
        model_pattern, schema = NPC_OUTFIT, b'ACNH villager outfit v1\0'
        if garment:
            schema = b'ACNH special outfit v1\0'
    if npc_attachment:
        model_pattern, schema = NPC_ATTACHMENT, b'ACNH NPC attachment v1\0'
    if (not model_pattern.fullmatch(name) or not 0 <= ordinal < 256 or not 0 < bones <= 256 or
            (outfit and (len(outfit) != 2 or not outfit[0] or (not garment and not outfit[1]) or
                         expression or npc_attachment)) or
            (npc_attachment and expression) or (remake and not npc_attachment)):
        raise ValueError('invalid live villager model, shape or skeleton')
    directory = (romfs / 'Model').resolve()
    archive = (directory / (name + SUFFIX)).resolve()
    if archive.parent != directory:
        raise ValueError('villager archive is outside the game Model directory')
    with archive.open('rb') as stream:
        source_digest = file_digest(stream, 'sha256').digest()
    key = sha256(schema + source_digest + repr((name, ordinal, bones, outfit or expression)).encode('ascii'))
    cache.mkdir(parents=True, exist_ok=True)
    path = cache / (key.hexdigest() + '.nxs')
    if not (remake or garment) and path.is_file() and path.with_suffix('.pose').is_file():
        print(f'live villager disk hit {name} shape={ordinal} expression={expression}', flush=True)
        return path, None, 0

    asset = _Bfres(_resource_member(archive, 'output.bfres'))
    model = asset.model(name)
    skeleton = asset.u64(model + 24)
    shapes = asset.sections(name)
    if ordinal >= len(shapes) or asset.u16(skeleton + 56) != bones:
        raise ValueError('live villager section or skeleton differs from its archive')
    part = shapes[ordinal]
    shape = asset.u64(model + 40) + ordinal * 96
    if not part.mesh_count or part.material in ('mCapVis', 'mOutside', 'mShadow', 'mWinterSnow'):
        raise ValueError('expected an authored color section')
    material = asset.u64(model + 56) + 168 * asset.u16(shape + 82)
    state = render_info(asset, material, RENDER_FIELDS)
    mode = state.get('gsys_render_state_mode')
    faces = alpha_blend_faces(asset, material) if mode == 'translucent' else None
    blend = faces == 'front' or ((special or garment is not None) and faces is not None)
    refs = asset.material_textures(model, shape, part.material)
    color = next((ref for ref in refs if re.search(r'_Alb(?:\.[0-9]+)?$', ref)), None)
    opacity = next((ref for ref in refs if re.search(r'_OP(?:\.[0-9]+)?$', ref)), None)
    albedo_alpha = False
    if (special or garment is not None) and faces == 'back' and part.material == 'mSoftmesh' and refs == (color,):
        assign = asset.u64(material + 32)
        choices = _assignments(asset, asset.u64(assign + 48), asset.u64(assign + 56)) if assign else {}
        albedo_alpha = choices.get('material_alpha') == '1000' and choices.get('material_alpha_channel') == '3'
    cutoff = state.get('gsys_alpha_test_value') if mode == 'mask' else None
    if (mode not in ('opaque', 'mask') and not blend or not color or blend and not (opacity or albedo_alpha) or
            mode == 'mask' and (not opacity or not isinstance(cutoff, (int, float)) or not 0 <= cutoff <= 1
                                or state.get('gsys_alpha_test_func') != 'gequal')):
        raise ValueError(f'unsupported villager material {part.material}')
    if expression:
        color = active_albedo(asset, model, part.material, expression)
    texture_archive, texture_maps = name, {}
    opacity_archive = name
    if outfit:
        if garment:
            category = 'm' + garment[1]
            if (part.material not in (category, 'mSoftmesh') or color != category + '_Alb' or
                    opacity not in (None, category + '_OP')):
                raise ValueError('unsupported special outfit texture slots')
        elif (part.material, mode, color, opacity) != ('mTops', 'mask', 'mTops_Alb', 'mTops_OP'):
            raise ValueError('unsupported villager outfit material or texture slots')
        texture_archive, texture_maps = outfit_maps(directory, opened, color, opacity, outfit, model=name)
        opacity_archive = texture_archive
        if garment:
            with next(iter(texture_maps)).open('rb') as stream:
                key.update(file_digest(stream, 'sha256').digest())
            path = cache / (key.hexdigest() + '.nxs')
            if path.is_file() and path.with_suffix('.pose').is_file():
                print(f'live NPC outfit disk hit {name} shape={ordinal} archive={texture_archive}', flush=True)
                return path, None, 0
    if remake:
        texture_archive, remake_path, textures = attachment_remake(directory, name, part.material, color, remake)
        texture_maps[remake_path] = textures
        if opacity and any(texture.name == opacity for texture in textures):
            opacity_archive = texture_archive
        with remake_path.open('rb') as stream:
            key.update(file_digest(stream, 'sha256').digest())
        path = cache / (key.hexdigest() + '.nxs')
        if path.is_file() and path.with_suffix('.pose').is_file():
            print(f'live NPC attachment disk hit {name} shape={ordinal} archive={texture_archive}', flush=True)
            return path, None, 0
    attachment = asset.u16(shape + 84)
    if attachment >= bones:
        raise ValueError('invalid villager attachment bone')
    bindings = matrix_bindings(asset, skeleton) if asset.data[shape + 90] else ()
    recipe = dict(archive=name, model=name, shape=part.name, color=(texture_archive, color),
                  opacity=(opacity_archive, opacity) if opacity else None, cutoff=cutoff, blend=blend,
                  blend_faces=faces,
                  joints=len(bindings), bindings=bindings)
    scene = decode_section(recipe, directory, untiler, {archive: asset}, texture_maps, {})
    label = 'NPC outfit' if garment else 'NPC attachment' if npc_attachment else 'villager'
    print(f'live {label} decoded {name} shape={ordinal} material={part.material} albedo={color} '
          f'archive={texture_archive}', flush=True)
    return path, (scene, bindings), -1 if bindings else attachment
