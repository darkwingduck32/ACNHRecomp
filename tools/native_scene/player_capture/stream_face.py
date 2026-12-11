"""Decode the active resident expression from its evaluated texture bindings."""
from hashlib import file_digest, sha256
import re
from struct import unpack_from

from tools.maxwell.bntx import find_textures

from ..albedo import decode_albedo, load_albedo
from ..bfres_geometry import _Bfres, _resource_member
from ..model_capture.skin import IDENTITY, matrix_bindings, vertex_influences
from ..snapshot import Instance, Mesh, Scene, Texture, write_snapshot
from ..tree_capture.canopy import _assignments, render_info
from .body import write_resident_section
from .cap import decode_bc7_albedo
from .expression import _EYE, _MOUTH, _fingerprint, _matching_textures
from .eye_base import authored_iris_rgb, bake_eye_texture
from .face import authored_skin_channels
from .face_variants import _face_mip
from .mouth_base import bake_mouth_texture
from .skin_base import bake_skin_base
from .stream_hair import hair_alpha_cutoff, linear_hair_color


DETAILS = {
    'EarL__mSkin': (2, 'mSkin_Alb'), 'EarR__mSkin': (3, 'mSkin_Alb'),
    'Nose00__mNose': (4, 'mNose_Alb'), 'Nose01__mNose': (5, 'mNose_Alb'), 'Nose02__mNose': (6, 'mNose_Alb'),
}

CHEEK_PARAMETERS = 'Bcsv/CharaMakeCheekTypeParam.bcsv'
PAINT_SHAPE = 'Paint__mPaint'


def rigid_head_geometry(asset, model, shape, bone):
    entry = asset.named_record(asset.u64(model + 40), asset.u16(model + 106), 96, b'FSHP', shape)
    bindings = matrix_bindings(asset, asset.u64(model + 24))
    if (asset.u16(entry + 84) != bone or asset.data[entry + 90:entry + 92] != b'\x01\x01' or
            len(bindings) != 31 or bindings[30] != (31, IDENTITY) or
            any(influence.joints[0] != 30 for influence in vertex_influences(asset, entry, len(bindings)))):
        raise ValueError('unexpected authored attachment for resident face section')
    geometry = asset.decode('PlayerBody', shape, 0, with_texcoords=True)
    if geometry.material != shape.split('__')[1] or not geometry.texcoords:
        raise ValueError('unexpected authored material for resident face section')
    return geometry, entry


def decode_face_paint(romfs, cache, archive, shape, bones, design):
    if (archive, shape, bones) != ('PlayerBody', PAINT_SHAPE, 1) or len(design) != 32 * 32 * 4:
        raise ValueError('invalid resident face paint request')
    body = romfs / 'Model/PlayerBody.Nin_NX_NVN.zs'
    digest = sha256(b'ACNH resident face paint v1\0' + design)
    with body.open('rb') as source:
        digest.update(file_digest(source, 'sha256').digest())
    cache.mkdir(parents=True, exist_ok=True)
    path = cache / (digest.hexdigest() + '.nxs')
    if path.is_file():
        print('live face paint disk hit', flush=True)
        return path

    asset = _Bfres(_resource_member(body, 'output.bfres'))
    model = asset.model('PlayerBody')
    geometry, entry = rigid_head_geometry(asset, model, shape, 0)
    material = asset.u64(model + 56) + 168 * asset.u16(entry + 82)
    state = {'gsys_render_state_mode': 'mask', 'gsys_render_state_display_face': 'both'}
    assignment = asset.u64(material + 32)
    options = _assignments(asset, asset.u64(assignment + 48), asset.u64(assignment + 56))
    expected = {'material_alpha': '0', 'material_alpha_channel': '3', 'albed_texcoord': '0', 'tex_coord0_uv': '0'}
    if (asset.material_textures(model, entry, 'mPaint') != ('mPaint_Alb',) or
            render_info(asset, material, state) != state or any(options.get(k) != v for k, v in expected.items())):
        raise ValueError('unsupported authored face paint material')
    mesh = Mesh(geometry.positions, geometry.indices, geometry.texcoords, 0,
                alpha_cutoff=hair_alpha_cutoff(asset, material))
    texture = Texture(32, 32, design, clamp=True)
    instance = Instance(0, (1, 1, 1, 1), IDENTITY)
    write_snapshot(path, Scene(1, 1, (*IDENTITY, 0, 0, 0, 1), (mesh,), (instance,), (texture,)))
    print('live face paint decoded', flush=True)
    return path


def cheek_albedo(data, selector):
    if len(data) < 28:
        raise ValueError('truncated resident cheek parameter table')
    count, stride, columns, endian, version, magic = unpack_from('<IIHBB4s', data)
    start = 28 + columns * 8
    if ((endian, version, magic) != (1, 1, b'VSCB') or not 0 <= selector < count or
            len(data) != start + count * stride):
        raise ValueError('invalid resident cheek parameter table')
    fields = dict(unpack_from('<II', data, 28 + i * 8) for i in range(columns))
    ordinal = fields.get(0x54706054, stride)
    name = fields.get(0xc05200e1, stride)
    row = start + selector * stride
    if ordinal + 2 > stride or name + 32 > stride or unpack_from('<H', data, row + ordinal)[0] != selector:
        raise ValueError('invalid resident cheek parameter row')
    texture, end, _ = data[row + name:row + name + 32].partition(b'\0')
    if not end or not re.fullmatch(rb'mCheek_Alb\.[0-2]', texture):
        raise ValueError('invalid resident cheek texture name')
    return texture.decode('ascii')


def decode_detail(romfs, untiler, cache, shape, selector, base_color, cheek_color):
    skin = (*linear_hair_color(base_color), 1)
    cheek = shape == 'Body__mCheek'
    if cheek:
        if selector not in (0, 1, 2):
            raise ValueError('invalid resident cheek texture')
        color_offset = linear_hair_color(cheek_color)
        preset = (romfs / CHEEK_PARAMETERS).read_bytes()
        albedo = cheek_albedo(preset, selector)
    else:
        if shape not in DETAILS or selector or cheek_color:
            raise ValueError('invalid rigid resident face section')
        bone, albedo = DETAILS[shape]
        color_offset = (0, 0, 0)

    body = romfs / 'Model/PlayerBody.Nin_NX_NVN.zs'
    key = sha256(b'ACNH resident detail v2\0' + repr((shape, selector, base_color, cheek_color)).encode('ascii'))
    with body.open('rb') as source:
        key.update(file_digest(source, 'sha256').digest())
    if cheek:
        key.update(sha256(preset).digest())
    cache.mkdir(parents=True, exist_ok=True)
    path = cache / (key.hexdigest() + '.nxs')
    if path.is_file():
        print(f'live resident detail disk hit {shape} selector={selector}', flush=True)
        return path

    texture = bake_skin_base(load_albedo(body, albedo, untiler), skin, additive=color_offset)
    if cheek:
        write_resident_section(path, body, 'mCheek', texture)
    else:
        asset = _Bfres(_resource_member(body, 'output.bfres'))
        model = asset.model('PlayerBody')
        geometry, _ = rigid_head_geometry(asset, model, shape, bone)
        instance = Instance(0, (1, 1, 1, 1), IDENTITY)
        mesh = Mesh(geometry.positions, geometry.indices, geometry.texcoords, 0)
        write_snapshot(path, Scene(1, 1, (*IDENTITY, 0, 0, 0, 1), (mesh,), (instance,), (texture,)))
    print(f'live resident detail decoded {shape} selector={selector}', flush=True)
    return path


def decode_skin(romfs, untiler, cache, selector):
    if not 0 <= selector <= 0xff:
        raise ValueError('invalid resident skin selector')
    body = romfs / 'Model/PlayerBody.Nin_NX_NVN.zs'
    presets = romfs / 'Bcsv/CharaMakeSkinColorParam.bcsv'
    key = sha256(b'ACNH resident skin v1\0' + bytes((selector,)))
    for source in (body, presets):
        with source.open('rb') as stream:
            key.update(file_digest(stream, 'sha256').digest())
    cache.mkdir(parents=True, exist_ok=True)
    path = cache / (key.hexdigest() + '.nxs')
    if path.is_file():
        print(f'live resident skin disk hit selector={selector}', flush=True)
        return path
    channels = authored_skin_channels(romfs, selector)
    color = (channels[8], channels[7], channels[6], 1.0)
    texture = bake_skin_base(load_albedo(body, 'mSkin_Alb', untiler), color)
    write_resident_section(path, body, 'mSkin', texture)
    print(f'live resident skin decoded selector={selector}', flush=True)
    return path


def _expression_pair(archive, names, spec, digests, *, source=None):
    _, _, format_code, width, levels = spec
    albedo = [source] if source is not None else []
    mix = []
    for texture in find_textures(str(archive)):
        if texture.name == names[0] and source is None:
            albedo.append(texture)
        elif texture.name == names[1]:
            mix.append(texture)
    if len(albedo) != 1 or len(mix) != 1:
        return None
    try:
        albedo_bytes = _face_mip(albedo[0], format_code, width, levels, width * (128 if width == 256 else 64))
        mix_bytes = _face_mip(mix[0], 0x2001, width, levels, width * 128)
    except ValueError:
        return None
    if (_fingerprint(albedo_bytes), _fingerprint(mix_bytes)) != digests:
        return None
    return albedo[0], mix[0]


def decode(romfs, untiler, cache, expression, selectors, albedo_digest, mix_digest, *, opened_archive=''):
    match = re.fullmatch(r'(mEye|mMouth)_([0-9]{1,2})', expression)
    if not match or not 0 <= selectors <= 0xffff or not albedo_digest or not mix_digest:
        raise ValueError('invalid evaluated facial expression')
    material, suffix = match.groups()
    eye = material == 'mEye'
    spec = _EYE if eye else _MOUTH
    albedo_name, mix_name = (f'{material}_{role}.{suffix}' for role in ('Alb', 'Mix'))
    model_dir = (romfs / 'Model').resolve()
    hint_pattern = r'PlayerEye(?:Bite)?[0-9]{2}' if eye else r'PlayerMouth[0-9]{2}'
    candidate = model_dir / (opened_archive + '.Nin_NX_NVN.zs')
    names, digests = (albedo_name, mix_name), (albedo_digest, mix_digest)
    pair = _expression_pair(candidate, names, spec, digests) if (
        re.fullmatch(hint_pattern, opened_archive) and candidate.is_file()) else None
    archive = candidate
    if pair is None:
        for fallback, texture, _ in _matching_textures(model_dir, spec, albedo_name, albedo_digest):
            if fallback == candidate:
                continue
            pair = _expression_pair(fallback, names, spec, digests, source=texture)
            if pair is not None:
                archive = fallback
                break
    if pair is None:
        raise ValueError('active face textures do not match an authored pair')
    body = model_dir / 'PlayerBody.Nin_NX_NVN.zs'
    skin = romfs / 'Bcsv/CharaMakeSkinColorParam.bcsv'
    iris = romfs / 'Bcsv/CharaMakeEyeColorParam.bcsv'
    key = sha256(b'ACNH resident expression v1\0' + repr((expression, selectors, albedo_digest, mix_digest)).encode())
    for path in (archive, body, skin, iris) if eye else (archive, body, skin):
        with path.open('rb') as stream:
            key.update(file_digest(stream, 'sha256').digest())
    cache.mkdir(parents=True, exist_ok=True)
    path = cache / (key.hexdigest() + '.nxs')
    if path.is_file():
        print(f'live face disk hit {expression} archive={archive.stem}', flush=True)
        return path
    skin_channels = authored_skin_channels(romfs, selectors & 0xff)
    skin_color = (skin_channels[8], skin_channels[7], skin_channels[6], 1.0)
    albedo = decode_albedo(pair[0], untiler)
    mix = decode_bc7_albedo(pair[1], untiler, (albedo.width, albedo.height),
                            format_code=0x2001, levels=spec[4]).getchannel('R').tobytes()
    if eye:
        texture = bake_eye_texture(albedo, mix, skin_color, authored_iris_rgb(romfs, selectors >> 8))
    else:
        texture = bake_mouth_texture(albedo, mix, skin_color)
    write_resident_section(path, body, material, texture)
    print(f'live face decoded {expression} archive={archive.stem}', flush=True)
    return path
