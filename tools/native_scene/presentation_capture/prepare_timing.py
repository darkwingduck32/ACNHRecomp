"""Summarize the owned frame wait and Vulkan preparation at the window boundary."""

from math import ceil
from statistics import median


def summarize_preparation(lines, sources, *, early):
    observed = {}
    for line in lines:
        _, marker, data = line.partition('native scene prepare timing ')
        if not marker:
            continue
        fields = data.split()
        if len(fields) != 5 or any(not field.isdigit() for field in fields):
            raise ValueError('Malformed native preparation timing row')
        source, replay, published, started, ready = map(int, fields)
        if source in observed or replay != source + int(early) or not 0 < published <= started < ready:
            raise ValueError('Invalid native preparation order or time')
        observed[source] = ((started - published) / 1e6, (ready - started) / 1e6)
    if sorted(observed) != list(sources):
        raise ValueError('Preparation timing does not cover the requested native frames')

    def stats(values):
        ordered = sorted(values)
        return dict(median=median(ordered), p95=ordered[ceil(.95 * len(ordered)) - 1], max=ordered[-1])

    waited, prepared = zip(*(observed[source] for source in sources))
    return dict(frames=len(prepared), first_ms=prepared[0], publication_wait_ms=stats(waited),
                preparation_ms=stats(prepared[1:] or prepared))
