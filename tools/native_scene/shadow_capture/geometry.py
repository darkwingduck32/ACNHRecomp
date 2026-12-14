"""Evaluate the rigid caster's geometric shadow projection before D16 rasterization."""
from math import cos, isfinite


def affine(rows, point):
    return tuple(sum(coefficient * value for coefficient, value in zip(row[:3], point)) + row[3] for row in rows)


def clip_position(position, model, view, projection, wave, drum):
    """Return NVN minus-one-to-one homogeneous clip coordinates."""
    if (len(position) != 3 or any(len(rows) != count or any(len(row) != 4 for row in rows)
                                 for rows, count in ((model, 3), (view, 3), (projection, 4))) or
        len(wave) != 4 or len(drum) != 4):
        raise ValueError('invalid directional-shadow vertex contract')
    if not all(isfinite(x) for terms in (position, *model, *view, *projection, wave, drum) for x in terms):
        raise ValueError('nonfinite directional-shadow vertex contract')

    x, y, z = affine(model, position)
    x_phase, z_phase = z * wave[2], x * wave[0]

    def profile(phase):
        return cos(phase) ** 2 * cos(3 * phase) * cos(5 * phase)

    caster = (x + 0.5 * wave[1] * profile(x_phase), y,
              z + 0.5 * wave[3] * profile(z_phase) + drum[1] * drum[2])
    return affine(projection, affine(view, caster))


def depth_coordinate(clip):
    """Map the visible NVN depth domain to normalized Vulkan depth."""
    _, _, z, w = clip
    if not all(map(isfinite, clip)) or w <= 0 or abs(z) > w:
        raise ValueError('clip point lies outside the positive-w shadow depth volume')
    return (z / w + 1) * 0.5
