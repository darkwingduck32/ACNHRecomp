"""Cross-check shoreline placement against the private historical sea draw trace."""
from argparse import ArgumentParser
from functools import cache
from pathlib import Path
import re

from ..bfres_geometry import decode_geometry, model_sections
from .selection import decode_acre_parts, pick_shoreline_acres, read_outside_acres


SEA_DRAW = re.compile(r'fs (?:fa26b7e08e326558|613329b58bbd1870) mode 4 indexed count (\d+) x1 ')
IDENTITY = (1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0)


def verify_archive(device_save: Path, game_root: Path, trace: Path) -> int:
    parts = decode_acre_parts((game_root / 'Bcsv/FieldOutsideParts.bcsv').read_bytes())
    grid = read_outside_acres(device_save)
    acres = {acre.translation: acre.archive for acre in pick_shoreline_acres(grid, parts)}

    @cache
    def sea_section_counts(model):
        archive = game_root / 'Model' / f'{model}.Nin_NX_NVN.zs'
        return {len(decode_geometry(archive, 'output.bfres', model, section.name).indices)
                for section in model_sections(archive, 'output.bfres', model)
                if section.material.startswith('mSeaWave') and section.mesh_count == 1}

    observations = set()
    matrix = ()
    with trace.open(encoding='utf-8', errors='replace') as stream:
        for line in stream:
            if line.startswith('  vs c4:'):
                matrix = tuple(float(value) for value in line.split(':', 1)[1].replace('|', '').split())
            elif line.startswith('draw '):
                match = SEA_DRAW.search(line)
                if match:
                    if len(matrix) != 16:
                        raise ValueError('missing model matrix in captured sea draw')
                    observations.add((matrix[:12], int(match[1])))
                matrix = ()
    if not observations:
        raise ValueError('no shoreline draw observations in trace')
    for model_matrix, index_count in observations:
        rotation = tuple(model_matrix[i] for i in (0, 1, 2, 4, 5, 6, 8, 9, 10))
        translation = model_matrix[3:12:4]
        if rotation != IDENTITY or translation not in acres:
            raise ValueError(f'sea draw has no matching exterior acre at {translation}')
        model = acres[translation]
        if index_count not in sea_section_counts(model):
            raise ValueError(f'{model} at {translation} has no sea section with {index_count} indexes')
    return len(observations)


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('device_save', type=Path, help='The copied save used for the supplied trace')
    parser.add_argument('game_root', type=Path, help='Local romfs')
    parser.add_argument('trace', type=Path, help='Private archived sea transform trace')
    args = parser.parse_args()
    print(f'{verify_archive(args.device_save, args.game_root, args.trace)} distinct placement and index-count matches')


if __name__ == '__main__':
    main()
