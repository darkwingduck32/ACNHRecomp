"""Bake the captured mSkin base-color term for the current UNORM preview."""
from dataclasses import replace
from math import isfinite

from ..terrain_material.ground import linear_to_srgb, srgb_to_linear


def bake_skin_base(texture, rgba, *, additive=(0, 0, 0)):
    """Apply the linear base-color constants to sRGB texels, preserving authored alpha."""
    if len(rgba) != 4 or rgba[3] != 1 or not all(isfinite(c) and c >= 0 for c in rgba):
        raise ValueError('invalid captured mSkin/const_color0')
    if not 0 < texture.width or not 0 < texture.height or len(texture.rgba) != texture.width * texture.height * 4:
        raise ValueError('invalid skin albedo texture extent')
    if len(additive) != 3 or not all(isfinite(c) and 0 <= c <= 1 for c in additive):
        raise ValueError('invalid captured cheek color offset')
    linear = tuple(srgb_to_linear(value / 255) for value in range(256))
    pixels = bytearray(texture.rgba)
    for channel, (tint, offset) in enumerate(zip(rgba[:3], additive, strict=True)):
        table = bytes(round(255 * linear_to_srgb(min(1, (value + offset) * tint))) for value in linear)
        pixels[channel::4] = texture.rgba[channel::4].translate(table)
    return replace(texture, rgba=bytes(pixels))
