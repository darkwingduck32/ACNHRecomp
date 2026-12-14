"""Compose the private terrain, resident and selected island sources for presentation."""

from argparse import ArgumentParser
import json
from pathlib import Path
import shutil

from ..house_capture import overlay as house
from ..hud_capture import bell_glyphs, dialogue_overlay, glyph_probe, minimap_overlay, road_picker_overlay, overlay as hud
from ..model_capture import home_room_probe_overlay, overlay as room, probe_volume_overlay
from ..player_capture import overlay as player
from ..reference_capture import overlay as terrain
from ..reference_capture import field_map_overlay
from ..terrain_material import overlay as grass
from ..tree_capture import overlay as trees
from ..water_capture import overlay as river
from . import overlay as presentation


def generate(game, generated, catalog, output, *, live_field=False, live_field_from=None, live_home_probe=False,
             live_greenhouse_probe=False):
    private = terrain.ROOT / 'private'
    catalog, output = catalog.resolve(), output.resolve()
    if not catalog.is_relative_to(private) or not output.is_relative_to(private) or output.exists():
        raise ValueError('Use an existing private catalog and a new private overlay directory')
    meta = json.loads((catalog / 'live-player-assets.json').read_text(encoding='ascii'))
    if live_greenhouse_probe and not (meta.get('stream_facilities') or 'facilities' in meta or 'facility' in meta):
        raise ValueError('The greenhouse probe requires live facility scene publication')
    main = game / 'exefs/main'
    analysis = game / 'analysis/main.bin'
    terrain.generate(main, analysis, generated, output, live_terrain_romfs=game / 'romfs',
                     live_river_bed=meta.get('river_bed', False), live_terrain_albedo=meta.get('terrain_albedo', False),
                     live_field_grass=bool(meta.get('field_grass_meshes')),
                     live_waterfalls=bool(meta.get('waterfall_meshes')))
    if 'house' in meta:
        house.generate(main, analysis, generated, output)
        house.generate_live(main, analysis, generated, output, catalog / 'live_house_catalog.h')
    player.generate(main, analysis, generated, output)
    player.generate_live(main, analysis, generated, output, catalog / 'live_player_catalog.h')
    if 'oak_mesh' in meta:
        trees.generate(main, analysis, generated, output)
        trees.generate_live(main, analysis, generated, output)
    if 'foreground' in meta:
        trees.generate_foreground(main, analysis, generated, output, catalog / 'live_foreground_catalog.h')
    live_models = any(meta.get(key) for key in ('stream_field_props', 'stream_facilities', 'stream_rooms')) or any(
        key in meta for key in ('room', 'field_models', 'facility', 'facilities'))
    if live_models:
        room.generate_live(main, analysis, output, catalog / 'live_room_catalog.h')
    if 'river_mesh' in meta:
        river.generate(main, analysis, generated, output, live=True)
    if 'grass_mesh' in meta:
        grass.generate(main, analysis, generated, grass_inputs=output)
    if 'clock_texture' in meta:
        hud.generate(main, analysis, generated, output, live_catalog=catalog / 'live_clock_catalog.h')
        if meta.get('clock_runtime'):
            header = output / 'native_clock_live.h'
            text = header.read_text(encoding='utf-8')
            layout = hud.HERE / 'clock_atlas_layout.h'
            header.write_text(f'#include "{layout.as_posix()}"\n' + text, encoding='utf-8')
        glyph_probe.generate(main, analysis, output)
    if 'minimap_texture' in meta:
        minimap_overlay.generate(main, analysis, generated, output, live=True)
        shutil.copyfile(catalog / 'live_minimap_catalog.h', output / 'live_minimap_catalog.h')
    if 'road_picker' in meta:
        phone_apps = bool(meta.get('road_picker', {}).get('runtime')) and 'dialogue' in meta
        road_picker_overlay.install(main, analysis, generated, output, catalog,
                                  hud_text='hud_text' in meta,
                                  nook_phone=any(key in meta for key in ('nook_phone', 'hud_text', 'dialogue')),
                                  reaction_wheel='reaction_wheel' in meta, reaction_list='reaction_list' in meta,
                                  critterpedia=phone_apps, nook_miles=phone_apps)
    if 'dialogue' in meta:
        dialogue_overlay.install(main, analysis, generated, output, catalog)
        bell_glyphs.build(game / 'romfs', catalog, meta['texture_count'])
        bell_glyphs.install(output, catalog)
    extras = catalog / 'live_scene_extras.h'
    presentation.generate(main, analysis, output, live_player=True, extras_catalog=extras if extras.is_file() else None,
                          live_house='house' in meta, live_clock='clock_texture' in meta,
                          live_minimap='minimap_texture' in meta, live_foreground='foreground' in meta,
                          live_room=live_models, live_road_picker='road_picker' in meta, live_dialogue='dialogue' in meta)
    terrain.bind_presentation_headers(output)
    stream_field = meta.get('stream_terrain') and 'shoreline_fingerprint' not in meta
    if live_field or live_field_from is not None or stream_field:
        field_map_overlay.install(main, analysis, generated, output, game / 'romfs', live_field_from, meta)
    if live_home_probe and (meta.get('stream_rooms') or 'room' in meta):
        home_room_probe_overlay.install(output, game, generated)
    if live_greenhouse_probe:
        probe_volume_overlay.install(output, game, generated)


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--game', type=Path, default=terrain.ROOT / 'private/game')
    parser.add_argument('--generated-main', type=Path, default=terrain.ROOT / 'private/handoff-camera/gen/main')
    parser.add_argument('--catalog', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--live-field', action='store_true', help='Read terrain and exterior acres from the running game')
    parser.add_argument('--live-field-from', type=Path,
                        help='Enable the live grid and validate a prebuilt shoreline against this copied save')
    parser.add_argument('--live-home-probe', action='store_true',
                        help='Publish evaluated home cube inputs when live furniture discovery is composed')
    parser.add_argument('--live-greenhouse-probe', action='store_true',
                        help='Observe evaluated greenhouse cube faces for the live facility renderer')
    args = parser.parse_args()
    try:
        generate(args.game, args.generated_main, args.catalog, args.output,
                 live_field=args.live_field, live_field_from=args.live_field_from,
                 live_home_probe=args.live_home_probe, live_greenhouse_probe=args.live_greenhouse_probe)
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
