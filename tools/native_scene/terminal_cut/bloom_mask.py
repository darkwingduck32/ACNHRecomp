"""Evaluate the isolated AGL bloom mask on linear RGBA samples."""
from dataclasses import dataclass
from math import isfinite
from struct import Struct

import numpy as np


UNIFORM = Struct('<8f')


@dataclass(frozen=True)
class BloomMask:
    """Fragment NVN uniform slot 0 at offsets 0x00 and 0x10."""

    luminance_alpha: tuple[float, float, float, float]
    cap_unused_gain_limit: tuple[float, float, float, float]

    @classmethod
    def read(cls, data):
        if len(data) != UNIFORM.size:
            raise ValueError('The bloom mask requires exactly two vec4s')
        words = UNIFORM.unpack(data)
        if not all(map(isfinite, words)):
            raise ValueError('The bloom mask parameters must be finite')
        return cls(words[:4], words[4:])


def fused(a, b, c):
    """Use a wide intermediate and round each fused result to binary32."""
    return (np.float64(a) * np.float64(b) + np.float64(c)).astype(np.float32)


def apply_mask(samples, material: BloomMask):
    """Apply the mask to already-filtered samples in linear space."""
    samples = np.asarray(samples, dtype=np.float32)
    if not samples.ndim or samples.shape[-1] != 4 or not np.isfinite(samples).all():
        raise ValueError('Expected finite linear RGBA samples')
    wr, wg, wb, wa = map(np.float32, material.luminance_alpha)
    cap, _, gain, limit = map(np.float32, material.cap_unused_gain_limit)
    rgb = np.minimum(samples[..., :3], limit)
    luma = fused(rgb[..., 2], wb, fused(rgb[..., 1], wg, rgb[..., 0] * wr))
    signal = np.clip(fused(samples[..., 3], wa, luma), 0, 1)
    with np.errstate(divide='ignore', invalid='ignore'):
        reciprocal = np.float32(1) / luma
        attenuation = np.clip(reciprocal * cap, 0, 1)
    weight = (attenuation * signal) * gain
    result = np.concatenate((rgb * weight[..., None], (samples[..., 3] * weight)[..., None]), axis=-1)
    if not np.isfinite(result).all():
        raise ValueError('The captured values do not yield a finite bloom mask')
    return result


def mask_seed_rgba16f(source, material: BloomMask):
    """Evaluate the witnessed full-size seed draw on a source-texture readback."""
    source = np.asarray(source, dtype=np.float16)
    if source.shape != (360, 640, 4):
        raise ValueError('Expected the 640 × 360 RGBA16F seed source')
    rgb = source[..., :3].astype(np.float32)
    left = rgb[0::2, 0::2] + rgb[1::2, 0::2]
    right = rgb[0::2, 1::2] + rgb[1::2, 1::2]
    samples = np.ones((180, 320, 4), dtype=np.float32)
    samples[..., :3] = (left + right) * np.float32(.25)
    # The stock view returns (R, G, B, ONE) before filtering.
    values = apply_mask(samples, material)
    nearest = values.astype(np.float16)
    grew = np.abs(nearest.astype(np.float32)) > np.abs(values)
    # The captured Vulkan attachment stores half values toward zero.
    return np.where(grew, np.nextafter(nearest, np.float16(0)), nearest)
