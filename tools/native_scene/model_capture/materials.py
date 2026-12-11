"""Authored inputs for supported native model materials."""
from math import isfinite
from struct import unpack_from

from ..bfres_geometry import GeometryError
from ..snapshot import Texture
from ..terrain_material.ground import linear_to_srgb
from ..tree_capture.canopy import _assignments, _dictionary_names, render_info

LOCALIZED_SIGN_ALBEDOS = {'mSignBoard_Alb', 'mWallSign_Alb', 'mSign_Alb', 'mBlackfridayDeco2_Alb'}


_ALPHA_BLEND = {
    'gsys_render_state_mode': 'translucent',
    'gsys_render_state_display_face': 'front',
    'gsys_render_state_blend_mode': 'color',
    'gsys_depth_test_enable': 'true',
    'gsys_depth_test_func': 'lequal',
    'gsys_depth_test_write': 'false',
    'gsys_alpha_test_enable': 'false',
    'gsys_color_blend_rgb_op': 'add',
    'gsys_color_blend_rgb_src_func': 'src_alpha',
    'gsys_color_blend_rgb_dst_func': 'one_minus_src_alpha',
    'gsys_color_blend_alpha_op': 'add',
    'gsys_color_blend_alpha_src_func': 'one',
    'gsys_color_blend_alpha_dst_func': 'zero',
}


def alpha_blend_faces(asset, material):
    state = render_info(asset, material, _ALPHA_BLEND)
    faces = state.get('gsys_render_state_display_face')
    state['gsys_render_state_display_face'] = 'front'
    if faces in ('front', 'back', 'both') and state == _ALPHA_BLEND:
        return faces


def is_alpha_blend(asset, material):
    return alpha_blend_faces(asset, material) == 'front'


def glass_back_front_only(asset, material):
    """Keep the authored face direction of opaque, inward-facing glass backing."""
    state = render_info(asset, material, ('gsys_render_state_mode', 'gsys_render_state_display_face'))
    if state != {'gsys_render_state_mode': 'opaque', 'gsys_render_state_display_face': 'front'}:
        return False
    assignment = asset.u64(material + 32)
    if not assignment or asset.name(asset.u64(assignment)) != 'Park_UBER':
        return False
    aliases = _assignments(asset, asset.u64(assignment + 32), asset.u64(assignment + 40))
    return aliases.get('_a0') == '_albgry0'


def constant_glass_rgb(asset, material):
    """Return the tint when a straight-alpha glass material uses constant diffuse color and UV0 opacity."""
    assignment = asset.u64(material + 32)
    if not assignment or asset.name(asset.u64(assignment)) != 'Park_UBER':
        return None
    choices = _assignments(asset, asset.u64(assignment + 48), asset.u64(assignment + 56))
    expected = {'material_diffuse_color': '100', 'material_alpha': '200', 'material_alpha_channel': '3',
                'opacity_texcoord': '0', 'tex_coord0_uv': '0'}
    aliases = _assignments(asset, asset.u64(assignment + 32), asset.u64(assignment + 40))
    if aliases.get('_op0') != '_o0' or any(choices.get(key) != value for key, value in expected.items()):
        return None

    records, dictionary, data = (asset.u64(material + offset) for offset in (0x50, 0x58, 0x60))
    names = _dictionary_names(asset, dictionary)
    asset.extent(records, 32 * len(names), 'glass parameter table')
    values = {}
    for name, kind, size in (('const_color0', 0x0f, 16), ('material_force_alpha', 0x0c, 4)):
        if names.count(name) != 1:
            raise GeometryError(f'incomplete authored glass parameter {name}')
        record = records + 32 * names.index(name)
        found_kind, found_size, offset = unpack_from('<BBH', asset.data, record + 16)
        if (found_kind, found_size) != (kind, size):
            raise GeometryError(f'unsupported authored glass parameter {name}')
        asset.extent(data + offset, size, 'glass parameter data')
        values[name] = unpack_from(f'<{size // 4}f', asset.data, data + offset)
    rgb = values['const_color0'][:3]
    if values['material_force_alpha'] != (1.0,) or any(not isfinite(v) or not 0 <= v <= 1 for v in rgb):
        return None
    return tuple(round(255 * linear_to_srgb(value)) for value in rgb)


def with_opacity(color, opacity, tint=None):
    from PIL import Image

    mask = opacity.convert('L')
    if tint is not None:
        rgba = Image.new('RGBA', mask.size, (*tint, 255))
    else:
        rgba = Image.frombytes('RGBA', (color.width, color.height), color.rgba)
        rgba = rgba.resize(mask.size, Image.Resampling.BILINEAR)
    rgba.putalpha(mask)
    return Texture(rgba.width, rgba.height, rgba.tobytes())
