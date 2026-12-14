"""Independent CPU evaluation of center-aligned water height and normal fields."""
from dataclasses import dataclass

import numpy as np


@dataclass(frozen=True)
class WaveField:
    texel_step: tuple[float, float]
    previous_weight: float
    height_weight: float
    neighbor_weight: float


def _fused(a, b, c):
    return (np.asarray(a, dtype=np.float64) * np.asarray(b, dtype=np.float64) + c).astype(np.float32)


def _offset_uv(plane, step, address):
    for axis, device_step, mode in zip((1, 0), step, address, strict=True):
        size = plane.shape[axis]
        offset = int(round(device_step * size))
        if offset <= 0 or np.float32(offset / size) != device_step:
            raise ValueError('wave field taps must land on texel centers')
        values = np.arange(size)
        if mode == 'repeat':
            advance, retreat = (values + offset) % size, (values - offset) % size
        elif mode == 'clamp':
            advance, retreat = (values + offset).clip(0, size - 1), (values - offset).clip(0, size - 1)
        else:
            raise ValueError('unsupported wave field addressing')
        yield np.take(plane, advance, axis=axis), np.take(plane, retreat, axis=axis)


def _write_pair(red, green, mask, previous, toward_zero):
    values = np.stack((red, green), axis=-1)
    result = values.astype(np.float16)
    if toward_zero:
        away = np.abs(result.astype(np.float32)) > np.abs(values)
        result[away] = np.nextafter(result[away], np.float16(0))
    if mask is not None:
        result[mask == 0] = previous[mask == 0]
    if not np.isfinite(result).all():
        raise ValueError('wave field produced a nonfinite attachment')
    return result


def solve_field(history, power, simulation, normal_step, normal_scale, normal_range, *, address, mask=None,
                previous_height=None, previous_normal=None, toward_zero=False):
    """Return RG16F wave height and signed normal planes for center-aligned level-zero views."""
    history = np.asarray(history, dtype=np.float32)
    power = np.asarray(power, dtype=np.float32)
    if (history.ndim != 3 or history.shape[-1] != 2 or not all(history.shape[:2])
            or power.shape != history.shape[:2] or not np.isfinite(history).all() or not np.isfinite(power).all()):
        raise ValueError('wave height history and injection grid extents or values are invalid')
    coefficients = np.asarray((*simulation.texel_step, simulation.previous_weight, simulation.height_weight,
                               simulation.neighbor_weight, *normal_step, normal_scale, *normal_range), dtype=np.float32)
    if not np.isfinite(coefficients).all() or len(coefficients) != 10:
        raise ValueError('wave field requires finite uniforms')
    step_u, step_v, lag, height_gain, neighbor_gain, normal_u, normal_v, scale, span_u, span_v = coefficients
    if span_u <= 0 or span_v <= 0:
        raise ValueError('wave normals require a positive nonzero range on each axis')
    if mask is not None:
        mask = np.asarray(mask, dtype=np.float32)
        if mask.shape != history.shape[:2] or not np.isfinite(mask).all():
            raise ValueError('wave field mask extent or values are invalid')
        previous_height = np.asarray(previous_height, dtype=np.float16)
        previous_normal = np.asarray(previous_normal, dtype=np.float16)
        if previous_height.shape != history.shape or previous_normal.shape != history.shape:
            raise ValueError('masked wave fields require previous height and normal destinations')
    red, green = history[:, :, 0], history[:, :, 1]
    (right, left), (down, up) = _offset_uv(red, (step_u, step_v), address)
    driven = red + power
    cardinal = right + ((down + up) + left)
    height = _write_pair(_fused(cardinal, neighbor_gain, _fused(green, lag, driven * height_gain)),
                         driven, mask, previous_height, toward_zero)
    normal = field_normal(height, (normal_u, normal_v), scale, (span_u, span_v), address=address, mask=mask,
                          previous_normal=previous_normal, toward_zero=toward_zero)
    return height, normal


def field_normal(height, normal_step, scale, normal_range, *, address, mask=None, previous_normal=None,
                 toward_zero=False):
    """Evaluate the normal stage independently from its actual RG16F height input."""
    rounded = np.asarray(height)[:, :, 0].astype(np.float32)
    normal_u, normal_v = map(np.float32, normal_step)
    span_u, span_v = map(np.float32, normal_range)
    scale = np.float32(scale)
    (right, left), (down, up) = _offset_uv(rounded, (normal_u, normal_v), address)
    diameter_u, diameter_v = np.float32(2) * span_u, np.float32(2) * span_v
    dx = ((right - left) * scale) * diameter_v
    dy = ((up - down) * scale) * diameter_u
    area = diameter_u * diameter_v
    inv_length = np.reciprocal(np.sqrt(_fused(area, area, _fused(dy, dy, dx * dx))))
    return _write_pair(-dx * inv_length, -dy * inv_length, mask, previous_normal, toward_zero)
