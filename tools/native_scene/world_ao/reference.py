"""Independent CPU evaluation of the Base_0 World AO height and depth outputs."""

import numpy as np


def project(parameters, positions, models):
    """Transform owned mesh vertices into Vulkan clip coordinates and the AO height varying."""
    def matrix(values, shape):
        return np.asarray(values, dtype=np.float32).reshape(shape)

    view = matrix(parameters.view, (3, 4))
    projection = matrix(parameters.projection, (4, 4))
    transforms = matrix(models, (-1, 3, 4))
    vertices = matrix(positions, (-1, 3))
    values = np.concatenate((view.flatten(), projection.flatten(), transforms.flatten(), vertices.flatten(),
                             np.asarray((*parameters.wave, parameters.drum_offset,
                                         parameters.drum_weight, parameters.height_datum))))
    if not np.isfinite(values).all() or tuple(projection[3]) != (0, 0, 0, 1):
        raise ValueError('expected finite World AO inputs and an orthographic projection')

    def extend(points):
        return np.concatenate((points, np.ones((*points.shape[:-1], 1), dtype=np.float32)), axis=-1)

    world = extend(vertices) @ transforms.swapaxes(-1, -2)
    adjusted = world.copy()

    def wave(phase):
        primary = np.cos(phase)
        return np.cos(np.float32(5) * phase) * (np.cos(np.float32(3) * phase) * (primary * primary))

    fx, amp_x, fz, amp_z = np.asarray(parameters.wave, dtype=np.float32)
    adjusted[..., 0] += np.float32(0.5) * amp_x * wave(world[..., 2] * fz)
    adjusted[..., 2] += np.float32(0.5) * amp_z * wave(world[..., 0] * fx)
    adjusted[..., 2] += np.float32(parameters.drum_offset) * np.float32(parameters.drum_weight)
    clip = extend(extend(adjusted) @ view.T) @ projection.T
    clip[..., 1] = -clip[..., 1]
    clip[..., 2] = np.float32(0.5) * (clip[..., 2] + clip[..., 3])
    return clip, world[..., 1]


def render(parameters, positions, indices, models, width, height, *, depth_clear=1., color_clear=(0, 0, 0, 0),
           red_only=False, cull_back=False):
    """Rasterize the orthographic Base_0 diagnostic on pixel centers with depth writes."""
    clip, varying = project(parameters, positions, models)
    vertices = clip[..., :3]
    vertices[..., :2] = (vertices[..., :2] + 1.) * np.asarray((width / 2, height / 2), dtype='float32')
    color = np.empty((height, width, 4), dtype='<f2')
    color[:, :] = color_clear
    depth = np.full((height, width), depth_clear, dtype='<f4')
    coverage = np.zeros((height, width), dtype=np.bool_)
    triangles = np.asarray(indices, dtype=np.intp).reshape(-1, 3)
    if np.any(triangles < 0) or np.any(triangles >= len(positions)):
        raise ValueError('World AO triangle index out of range')

    def edge(a, b, x, y):
        return (b[0] - a[0]) * (y - a[1]) - (b[1] - a[1]) * (x - a[0])

    for points, values in zip(vertices, varying, strict=True):
        for indices in triangles:
            a, b, c = points[indices]
            area = edge(a, b, c[0], c[1])
            if area == 0 or cull_back and area > 0:
                continue
            left, top = np.maximum(0, np.floor(np.min((a[:2], b[:2], c[:2]), axis=0))).astype(int)
            right, bottom = np.minimum((width, height), np.ceil(np.max((a[:2], b[:2], c[:2]), axis=0))).astype(int)
            if left >= right or top >= bottom:
                continue
            y, x = np.ogrid[top:bottom, left:right]
            x, y = x.astype(np.float32) + np.float32(0.5), y.astype(np.float32) + np.float32(0.5)
            wa, wb, wc = edge(b, c, x, y) / area, edge(c, a, x, y) / area, edge(a, b, x, y) / area
            z = wa * a[2] + wb * b[2] + wc * c[2]
            target_depth, target_color = depth[top:bottom, left:right], color[top:bottom, left:right]
            covered = (wa >= 0) & (wb >= 0) & (wc >= 0) & (z >= 0) & (z <= 1) & (z <= target_depth)
            surface = wa * values[indices[0]] + wb * values[indices[1]] + wc * values[indices[2]]
            height_output = (surface - np.float32(parameters.height_datum)) - np.float32(0.1)
            target_depth[covered] = z[covered]
            target_color[covered, 0] = height_output[covered]
            if not red_only:
                target_color[covered, 1:3] = 0
                target_color[covered, 3] = 1
            coverage[top:bottom, left:right] |= covered
    return color, depth, coverage
