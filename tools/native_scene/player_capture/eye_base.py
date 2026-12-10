"""Prepare the resident's authored eye inputs and evaluate the proven base color stage."""
from dataclasses import dataclass
from math import isfinite
from struct import unpack_from

from ..snapshot import Instance, Mesh, Texture
from ..terrain_material.ground import linear_to_srgb, srgb_to_linear
from .body import _IDENTITY, _smooth_part
from .cap import load_bc7_albedo
from .expression import load_expression_asset
from .face import _face_rows, select_skin_const_color0
from .face_mix import qualify_mix
from .selection import select_player
from ..bfres_geometry import _Bfres, _resource_member


def authored_iris_rgb(game_root, ordinal):
    """Read the three game-ordered channels from the authored eye-color row."""
    data = (game_root / 'Bcsv/CharaMakeEyeColorParam.bcsv').read_bytes()
    count, stride, columns, endian, version, magic = unpack_from('<IIHBB4s', data)
    start = 28 + columns * 8
    if (endian, version, magic) != (1, 1, b'VSCB') or len(data) != start + count * stride:
        raise ValueError('unsupported authored eye-color table')
    if not 0 <= ordinal < count:
        raise ValueError('eye-color selector exceeds the authored table')
    fields = dict(unpack_from('<II', data, 28 + 8 * i) for i in range(columns))
    keys = (0xA05E5F9F, 0x085E476D, 0x68BED0EF)
    if fields.get(0x54706054, stride) + 2 > stride or any(fields.get(k, stride) + 4 > stride for k in keys):
        raise ValueError('missing authored iris color channels')
    row = start + ordinal * stride
    if unpack_from('<H', data, row + fields[0x54706054])[0] != ordinal:
        raise ValueError('eye-color row ordinal and ID differ')
    rgb = tuple(unpack_from('<f', data, row + fields[key])[0] for key in keys)
    if not all(map(isfinite, rgb)):
        raise ValueError('nonfinite authored iris RGB')
    return rgb


def select_iris_rgb(capture, game_root):
    """Accept only a witnessed current preset equal to its authored table value."""
    rows = {(row.word(0), row.floats(4, 4)) for row in _face_rows(capture, 4)}
    if len(rows) != 1:
        raise ValueError('expected one resident iris preset assignment')
    (ordinal, rgba), = rows
    rgb = authored_iris_rgb(game_root, ordinal)
    if rgba != (*rgb, 1.0):
        raise ValueError('runtime iris preset differs from its authored row')
    return ordinal, rgb


@dataclass(frozen=True)
class EyeInputs:
    mesh: Mesh
    instance: Instance
    albedo: Texture
    mix_red: bytes
    skin_color: tuple[float, float, float, float]
    archive: str
    albedo_name: str
    mix_name: str
    skin_selector: int


def load_eye_inputs(capture, game_root, untiler, *, bone_palette=None, expression=None):
    """Resolve the observed albedo and prepare the authored same-expression Mix map."""
    asset = expression if expression is not None else load_expression_asset(capture, game_root, material='mEye')
    if len(asset.archives) != 1:
        raise ValueError('eye base requires an unambiguous companion map archive')
    archive, = asset.archives
    name = asset.texture.name
    extent = (256, 128)
    albedo = load_bc7_albedo(archive, untiler, name, extent)
    mix_name = name.replace('_Alb.', '_Mix.')
    mix = load_bc7_albedo(archive, untiler, mix_name, extent, format_code=0x2001)
    selector, tint = select_skin_const_color0(capture, game_root)
    geometry = asset.geometry
    if bone_palette is None:
        mesh = Mesh(asset.positions, geometry.indices, geometry.texcoords, 0)
        instance = Instance(0, (1, 1, 1, 1), _IDENTITY)
    else:
        body, = (part for part in select_player(capture).parts if part.name == 'PlayerBody')
        archive_body = game_root / 'Model/PlayerBody.Nin_NX_NVN.zs'
        resource = _Bfres(_resource_member(archive_body, 'output.bfres'))
        _, mesh, instance = _smooth_part(resource, 'PlayerBody', 'Body__mEye', body.bones,
                                         (46, 30, 1), textured=True, bone_palette=bone_palette)
    return EyeInputs(mesh, instance, Texture(*extent, albedo.tobytes()), mix.getchannel('R').tobytes(),
                     tint, archive.name, name, mix_name, selector)


def bake_eye_base(inputs: EyeInputs, *, iris_rgb):
    """Apply measured linear mEye/const_color2, omitting the view-dependent term."""
    return bake_eye_texture(inputs.albedo, inputs.mix_red, inputs.skin_color, iris_rgb)


def bake_eye_texture(albedo, mix_red, skin_color, iris_rgb):
    if len(iris_rgb) != 3 or len(skin_color) != 4 or not all(isfinite(c) for c in (*iris_rgb, *skin_color)):
        raise ValueError('eye base requires a measured finite linear iris RGB')
    width, height = albedo.width, albedo.height
    source = albedo.rgba
    if len(source) != 4 * width * height or len(mix_red) != width * height:
        raise ValueError('eye albedo and Mix grid extents differ')
    linear = tuple(srgb_to_linear(v / 255) for v in range(256))
    baked = bytearray(len(source))
    for pixel, mix in enumerate(mix_red):
        i = 4 * pixel
        alpha = source[i + 3] / 255
        for channel, tint in enumerate(iris_rgb):
            iris_term = max(0, min(1, linear[source[i + channel]] + alpha * tint))
            result = max(0, min(1, iris_term + mix / 255 * skin_color[channel]))
            baked[i + channel] = round(255 * linear_to_srgb(result))
        baked[i + 3] = 255
    return Texture(width, height, bytes(baked))


def load_eye_base(capture, game_root, untiler, *, bone_palette):
    """Compose the eye only from matching live albedo, Mix and iris values."""
    expression = load_expression_asset(capture, game_root, material='mEye')
    qualify_mix(capture, expression)
    iris_selector, iris_rgb = select_iris_rgb(capture, game_root)
    inputs = load_eye_inputs(capture, game_root, untiler, bone_palette=bone_palette, expression=expression)
    digests = {}
    for subtype, role in ((2, 'albedo'), (5, 'mix')):
        digest, = {unpack_from('<Q', row.words)[0] for row in capture.rows
                   if row.frame == capture.frame and row.kind == 79 and row.subtype == subtype}
        digests[f'{role}_fingerprint'] = digest
    report = dict(frame=capture.frame, material='mEye', archive=inputs.archive, albedo=inputs.albedo_name,
                  mix=inputs.mix_name, iris_selector=iris_selector, iris_rgba=(*iris_rgb, 1.0),
                  skin_selector=inputs.skin_selector, **digests)
    return inputs.mesh, inputs.instance, bake_eye_base(inputs, iris_rgb=iris_rgb), report


def cpp_eye_profile(report, mesh_index):
    rgba = ', '.join(f'{value.hex()}f' for value in report['iris_rgba'])
    return (
        f'#define NX_PLAYER_CATALOG_EYE_MESH {mesh_index}u\n'
        f'#define NX_PLAYER_CATALOG_EYE_FINGERPRINT 0x{report["albedo_fingerprint"]:016x}ull\n'
        f'#define NX_PLAYER_CATALOG_EYE_MIX_FINGERPRINT 0x{report["mix_fingerprint"]:016x}ull\n'
        f'#define NX_PLAYER_CATALOG_EYE_SKIN_SELECTOR {report["skin_selector"]}u\n'
        f'#define NX_PLAYER_CATALOG_EYE_IRIS_SELECTOR {report["iris_selector"]}u\n'
        f'#define NX_PLAYER_CATALOG_EYE_IRIS_RGBA {{{rgba}}}\n'
    )
