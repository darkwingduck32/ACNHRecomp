"""Report typed grass inputs and compare their bits to an optional stock shader sample."""

from argparse import ArgumentParser
import json
from pathlib import Path
from struct import pack

from ..capture import read_capture
from .assets import GRASS_AUTHOR_SITES, GRASS_ROW_KIND as KIND, is_grass_row
from .ground import authored_material, material_srt_rows


EVENTS = ('before_pass', 'calendar_author', 'scroll_author', 'projection_author')


def bits(row, start, count):
    return [row.word(index) for index in range(start, start + count)]


def groups(row, start, count, width):
    return [row.floats(index, width) for index in range(start, start + count * width, width)]


def report(capture, *, require_stock=False):
    authored = {}
    stock = None
    for row in capture.rows:
        if not is_grass_row(row):
            continue
        if row.subtype == 4:
            if stock or row.frame != capture.frame + 1:
                raise ValueError('unexpected stock grass sample')
            stock = row
            continue
        if row.fields[1] != GRASS_AUTHOR_SITES.get(row.subtype) or row.frame not in range(capture.frame - 1, capture.frame + 2):
            raise ValueError('unexpected grass author observation')
        name = EVENTS[row.subtype]
        key = (row.frame, name)
        if key in authored:
            raise ValueError(f'duplicate grass author observation for {key}')
        authored[key] = row
    source = authored.get((capture.frame, 'before_pass'))
    if not source:
        raise ValueError(f'no typed grass inputs before the outdoor pass at frame {capture.frame}')
    if require_stock and not stock:
        raise ValueError('no independent stock grass shader sample')

    result = {
        'source_frame': capture.frame,
        'typed_scene': hex(source.fields[0]),
        'typed_calendar_coordinate': source.floats(0, 1)[0],
        'typed_calendar_word': f'{source.word(0):08x}',
        'typed_projected_rows': groups(source, 1, 3, 4),
        'typed_uv_scroll': groups(source, 13, 3, 2),
        'typed_field_wave': source.floats(19, 4),
        'source_observations': [
            {'frame': frame, 'event': name, 'same_scene': row.fields[0] == source.fields[0],
             'calendar_coordinate': row.floats(0, 1)[0], 'uv_scroll': groups(row, 13, 3, 2)}
            for (frame, name), row in sorted(authored.items())
        ],
    }
    if stock:
        # Digest exact rows independently. One projection can be shader-specific even
        # when the seasonal scalar and field wave use the same scene source.
        result.update(
            stock_replay_frame=stock.frame,
            stock_calendar_coordinate=stock.floats(0, 1)[0],
            stock_calendar_word=f'{stock.word(0):08x}',
            calendar_matches=source.word(0) == stock.word(0),
            stock_projected_rows=groups(stock, 1, 2, 4),
            stock_projection_scene_row_matches=[
                [index for index in range(3) if bits(source, 1 + index * 4, 4) == bits(stock, offset, 4)]
                for offset in (1, 5)
            ],
            stock_material_srt_rows=groups(stock, 9, 4, 4),
            stock_field_wave=stock.floats(25, 4),
            field_wave_matches=bits(source, 19, 4) == bits(stock, 25, 4),
            stock_uniforms={name: hex(address) for name, address in zip(
                ('fragment_user0', 'vertex_user0', 'vertex_material'), stock.fields[3:])},
        )
    return result


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path)
    parser.add_argument('--output', type=Path)
    parser.add_argument('--require-stock', action='store_true')
    parser.add_argument('--romfs', type=Path, help='Compare stock UV coefficients to the authored mGrass asset')
    args = parser.parse_args()
    try:
        result = report(read_capture(args.capture), require_stock=args.require_stock)
        if args.romfs:
            authored = authored_material(args.romfs / 'Model/FldUnit.Nin_NX_NVN.zs')
            rows = [row for index in range(2) for row in material_srt_rows(authored['texture_srt'][f'tex_srt{index}'])]
            result['asset_material_srt_rows'] = rows
            stock = result.get('stock_material_srt_rows')
            if stock:
                result['asset_material_srt_matches'] = [pack('<4f', *a) == pack('<4f', *b)
                                                        for a, b in zip(rows, stock, strict=True)]
        encoded = json.dumps(result, indent=2, allow_nan=False) + '\n'
        if args.output:
            args.output.write_text(encoded, encoding='utf-8')
        else:
            print(encoded, end='')
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
