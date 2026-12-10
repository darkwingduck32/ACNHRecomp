"""Convert the reference terrain camera to the snapshot's clip convention."""
from math import isfinite


OUTDOOR_BENT_VIEW_CALLER = 0x7A8830


def vulkan_view_projection(view, projection):
    """Compose the guest's row-major 3×4 view and 4×4 projection."""
    if len(view) != 12 or not all(isfinite(value) for value in view):
        raise ValueError('invalid view matrix')
    if len(projection) != 16 or not all(isfinite(value) for value in projection):
        raise ValueError('invalid projection matrix')
    view = (*view, 0, 0, 0, 1)
    rows = [tuple(sum(projection[row * 4 + k] * view[k * 4 + col] for k in range(4))
                  for col in range(4)) for row in range(4)]
    # The reference uses a negative-height viewport and the NVN -w..w depth domain.
    # Apply both changes in the matrix for a positive-height Vulkan viewport.
    x, y, z, w = rows
    return (*x, *(-component for component in y), *(0.5 * (a + b) for a, b in zip(z, w)), *w)
