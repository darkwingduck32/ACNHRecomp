"""Load an admitted villager section and its evaluated expression texture."""
from hashlib import file_digest, sha256
import re

from tools.maxwell.bntx import find_textures, parse_bntx

from ..bfres_geometry import _Bfres, _resource_member
from ..tree_capture.canopy import render_info
from ..tree_capture.foreground_assets import RENDER_FIELDS, SUFFIX
from .materials import is_alpha_blend
from .skin import IDENTITY, matrix_bindings
from .stream_world_assets import decode as decode_section


VILLAGER = re.compile(r'NpcNml[A-Z][a-z]{2}[0-9]{2}')
VILLAGER_OUTFIT = re.compile(r'NpcNmlTops[A-Z][a-z]{2}(?:Onepiece|Tshirts)[HLN]')
OUTFIT_ARCHIVE = re.compile(r'TopsTex[A-Za-z0-9_]{1,56}')


def packed_fingerprint(texture):
    digest = 14695981039346656037
    for byte in texture.tiled():
        digest = ((digest ^ byte) * 1099511628211) & 0xffffffffffffffff
    return digest


def outfit_maps(directory, opened, color, opacity, digests):
    """Match the bound color and cutout to a texture archive opened during play."""
    for name in sorted(set(opened)):
        if not OUTFIT_ARCHIVE.fullmatch(name):
            raise ValueError('invalid live outfit texture archive name')
        path = (directory / (name + SUFFIX)).resolve()
        if path.parent != directory:
            raise ValueError('outfit texture archive is outside the game Model directory')
        if not path.is_file():
            continue
        entries = tuple(find_textures(str(path)))
        for texture_name, digest in zip((color, opacity), digests, strict=True):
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


def section(romfs, untiler, cache, name, ordinal, bones, expression=0, *, outfit=(), opened=()):
    model_pattern = VILLAGER_OUTFIT if outfit else VILLAGER
    if (not model_pattern.fullmatch(name) or not 0 <= ordinal < 256 or not 0 < bones <= 256 or
            (outfit and (len(outfit) != 2 or not all(outfit) or expression))):
        raise ValueError('invalid live villager model, shape or skeleton')
    directory = (romfs / 'Model').resolve()
    archive = (directory / (name + SUFFIX)).resolve()
    if archive.parent != directory:
        raise ValueError('villager archive is outside the game Model directory')
    with archive.open('rb') as stream:
        source_digest = file_digest(stream, 'sha256').digest()
    schema = b'ACNH villager outfit v1\0' if outfit else b'ACNH villager section v1\0'
    key = sha256(schema + source_digest + repr((name, ordinal, bones, outfit or expression)).encode('ascii'))
    cache.mkdir(parents=True, exist_ok=True)
    path = cache / (key.hexdigest() + '.nxs')
    if path.is_file() and path.with_suffix('.pose').is_file():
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
    blend = mode == 'translucent' and is_alpha_blend(asset, material)
    refs = asset.material_textures(model, shape, part.material)
    color = next((ref for ref in refs if re.search(r'_Alb(?:\.[0-9]+)?$', ref)), None)
    opacity = next((ref for ref in refs if re.search(r'_OP(?:\.[0-9]+)?$', ref)), None)
    cutoff = state.get('gsys_alpha_test_value') if mode == 'mask' else None
    if (mode not in ('opaque', 'mask') and not blend or not color or blend and not opacity or
            mode == 'mask' and (not opacity or not isinstance(cutoff, (int, float)) or not 0 <= cutoff <= 1
                                or state.get('gsys_alpha_test_func') != 'gequal')):
        raise ValueError(f'unsupported villager material {part.material}')
    if expression:
        color = active_albedo(asset, model, part.material, expression)
    texture_archive, texture_maps = name, {}
    if outfit:
        if (part.material, mode, color, opacity) != ('mTops', 'mask', 'mTops_Alb', 'mTops_OP'):
            raise ValueError('unsupported villager outfit material or texture slots')
        texture_archive, texture_maps = outfit_maps(directory, opened, color, opacity, outfit)
    attachment = asset.u16(shape + 84)
    if attachment >= bones:
        raise ValueError('invalid villager attachment bone')
    bindings = matrix_bindings(asset, skeleton) if asset.data[shape + 90] else ()
    recipe = dict(archive=name, model=name, shape=part.name, color=(texture_archive, color),
                  opacity=(texture_archive, opacity) if opacity else None, cutoff=cutoff, blend=blend,
                  joints=len(bindings), bindings=bindings)
    scene = decode_section(recipe, directory, untiler, {archive: asset}, texture_maps, {})
    print(f'live villager decoded {name} shape={ordinal} material={part.material} albedo={color} '
          f'archive={texture_archive}', flush=True)
    return path, (scene, bindings), -1 if bindings else attachment
