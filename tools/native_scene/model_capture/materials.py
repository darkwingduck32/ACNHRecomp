"""Render state for the native model catalog's straight-alpha pass."""
from ..tree_capture.canopy import render_info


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
