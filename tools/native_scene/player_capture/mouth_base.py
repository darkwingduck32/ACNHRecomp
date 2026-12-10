"""Bake the measured first-stage resident mouth base for an opt-in preview."""
from dataclasses import replace
from struct import unpack_from

from ..albedo import load_albedo
from ..terrain_material.ground import linear_to_srgb, srgb_to_linear
from ..snapshot import Instance, Mesh
from ..bfres_geometry import _Bfres, _resource_member
from .body import _IDENTITY, _smooth_part
from .cap import load_bc7_albedo
from .expression import load_expression_asset
from .face import select_skin_const_color0
from .selection import select_player


def bake_mouth_texture(albedo, mix_red, skin_color):
    cells = albedo.width * albedo.height
    if len(albedo.rgba) != 4 * cells or len(mix_red) != cells:
        raise ValueError('mouth albedo and Mix grid extents differ')
    srgb = tuple(srgb_to_linear(value / 255) for value in range(256))
    baked = bytearray(albedo.rgba)
    for pixel, weight in enumerate(mix_red):
        factor = weight / 255
        for channel, color in enumerate(skin_color[:3]):
            at = 4 * pixel + channel
            value = srgb[albedo.rgba[at]] * (1 - factor) + color * factor
            baked[at] = round(255 * linear_to_srgb(max(0, min(1, value))))
        baked[4 * pixel + 3] = 255
    return replace(albedo, rgba=bytes(baked))


def load_mouth_base(capture, game_root, untiler, *, bone_palette=None):
    """Return a posed mouth mesh, local-slot albedo and precise source coverage."""
    asset = load_expression_asset(capture, game_root, material='mMouth')
    if len(asset.archives) != 1:
        raise ValueError('mouth base requires an unambiguous companion map archive')
    archive, = asset.archives
    name = asset.texture.name
    albedo = load_albedo(archive, name, untiler)
    mix_name = name.replace('_Alb.', '_Mix.')
    mix = load_bc7_albedo(archive, untiler, mix_name, (128, 128), format_code=0x2001, levels=8)
    selector, tint = select_skin_const_color0(capture, game_root)
    baked = bake_mouth_texture(albedo, mix.getchannel('R').tobytes(), tint)
    geometry = asset.geometry
    if bone_palette is None:
        mesh = Mesh(asset.positions, geometry.indices, geometry.texcoords, 0)
        instance = Instance(0, (1, 1, 1, 1), _IDENTITY)
    else:
        body, = (part for part in select_player(capture).parts if part.name == 'PlayerBody')
        body_archive = game_root / 'Model/PlayerBody.Nin_NX_NVN.zs'
        body_asset = _Bfres(_resource_member(body_archive, 'output.bfres'))
        _, mesh, instance = _smooth_part(body_asset, 'PlayerBody', 'Body__mMouth', body.bones,
                                         (46, 30, 1), textured=True, bone_palette=bone_palette)
    binding, = {unpack_from('<Q', row.words)[0] for row in capture.rows
                if row.kind == 79 and row.subtype == 3 and row.frame == capture.frame}
    report = dict(frame=capture.frame, material=geometry.material, archive=archive.name,
                  albedo=name, albedo_fingerprint=binding, mix=mix_name, skin_selector=selector, const_color0=tint,
                  rgb_policy='linear lerp of bound albedo toward captured skin color by authored Mix.r',
                  companion_binding='authored same-suffix map', view_and_lighting='unmodeled')
    return mesh, instance, baked, report


def cpp_mouth_profile(report, mesh_index):
    """Return live catalog definitions for a deliberately selected mouth base profile."""
    return (
        f'#define NX_PLAYER_CATALOG_MOUTH_MESH {mesh_index}u\n'
        f'#define NX_PLAYER_CATALOG_MOUTH_FINGERPRINT 0x{report["albedo_fingerprint"]:016x}ull\n'
        f'#define NX_PLAYER_CATALOG_MOUTH_SKIN_SELECTOR {report["skin_selector"]}u\n'
    )
