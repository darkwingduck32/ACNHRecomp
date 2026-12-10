"""Bake the captured mSkin base-color term for the current UNORM preview."""
from dataclasses import replace
from math import isfinite

from ..terrain_material.ground import linear_to_srgb, srgb_to_linear


def bake_skin_base(texture, rgba):
    """Apply the linear RGB constant to sRGB texels, preserving authored alpha."""
    if len(rgba) != 4 or rgba[3] != 1 or not all(isfinite(c) and c >= 0 for c in rgba):
        raise ValueError('invalid captured mSkin/const_color0')
    if not 0 < texture.width or not 0 < texture.height or len(texture.rgba) != texture.width * texture.height * 4:
        raise ValueError('invalid skin albedo texture extent')
    linear = tuple(srgb_to_linear(value / 255) for value in range(256))
    pixels = bytearray(texture.rgba)
    for channel, tint in enumerate(rgba[:3]):
        table = bytes(round(255 * linear_to_srgb(min(1, value * tint))) for value in linear)
        pixels[channel::4] = texture.rgba[channel::4].translate(table)
    return replace(texture, rgba=bytes(pixels))
