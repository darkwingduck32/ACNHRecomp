"""Retire the guest staging for terrain placements owned by the native viewer."""

from ..reference_capture.overlay import in_function


def replace_once(text, before, after):
    if text.count(before) != 1:
        raise ValueError(f'expected one terrain staging marker {before!r}')
    return text.replace(before, after, 1)


def patch_terrain_capture(text):
    text = replace_once(text, '    const TerrainModel* terrain;\n};',
                        '    const TerrainModel* terrain;\n    bool retire_staging = false;\n};')
    text = replace_once(text, 'struct ProducerBatch {\n    uint32_t catalog_nodes = 0;',
                        'struct ProducerBatch {\n    uint32_t catalog_nodes = 0, retired_staging = 0;')
    text = replace_once(text, '                ++result.catalog_nodes;',
                        '                ++result.catalog_nodes;\n'
                        '                result.retired_staging += placement.retire_staging;')

    start = text.index('inline void enqueue(U owner, U node, U base,')
    end = text.index('\ninline void look(', start)
    enqueue = text[start:end].replace('inline void enqueue(', 'inline bool enqueue(', 1)
    enqueue = replace_once(enqueue, 'U model, U matrix) {',
                           'U model, U matrix, bool retire_staging = false) {')
    enqueue = enqueue.replace('return;', 'return false;')
    enqueue = replace_once(enqueue, '        const auto capacity =',
                           '        placement.retire_staging = strict && retire_staging && placement.terrain;\n'
                           '        const auto capacity =')
    enqueue = replace_once(enqueue, '        record->producers.add(frame_id, indexed, start);',
                           '        record->producers.add(frame_id, indexed, start);\n'
                           '        return indexed && placement.retire_staging;')
    enqueue = replace_once(enqueue, '        record->failed = true;',
                           '        record->failed = true;\n        return false;')
    text = text[:start] + enqueue + text[end:]

    text = replace_once(text, '        uint32_t enrolled = 0, catalog_nodes = 0;',
                        '        uint32_t enrolled = 0, catalog_nodes = 0, retired_staging = 0;')
    text = replace_once(text, '                catalog_nodes = batch.catalog_nodes;',
                        '                catalog_nodes = batch.catalog_nodes;\n'
                        '                retired_staging = batch.retired_staging;')
    return replace_once(text, '        if (producer_only && status != NATIVE_SCENE_LIVE_OK)', '''
        if (retired_staging && status == NATIVE_SCENE_LIVE_OK)
            std::fprintf(stderr, "native scene terrain staging retired %llu %u\\n",
                         static_cast<unsigned long long>(frame_id), retired_staging);
        if (producer_only && status != NATIVE_SCENE_LIVE_OK)'''.lstrip('\n'))


def patch_terrain_enqueue(text):
    def patch(body):
        if body.count('\nL_146B05C:;') != 1:
            raise ValueError('expected the terrain producer epilogue')
        return replace_once(body, '    native_capture::live::enqueue(x24,x8,x12,x9,x1,nx::ld<uint64_t>(x29-8));', '''
    {
        static const bool retire_staging = native_scene::exclusive::account_only() &&
            native_scene::exclusive::setting("NX_NATIVE_SCENE_SKIP_TERRAIN_STAGING", "1");
        // Flag bit zero requests extra model state changes in the guest.
        if (native_capture::live::enqueue(x24,x8,x12,x9,x1,nx::ld<uint64_t>(x29-8),
                                          retire_staging && !(x3 & 1))) {
            // Preserve the model reset before bypassing uniforms and the intrusive draw list.
            nx::st<uint32_t>(nx::ld<uint64_t>(x1 + 0x18ull) + 0xa4ull, 0xffffu);
            goto L_146B05C;
        }
    }'''.lstrip('\n'))

    return in_function(text, '0146AB80', patch)
