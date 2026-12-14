"""Use the native scene as the final image source in a private Windows player."""
from argparse import ArgumentParser
from hashlib import sha256
import json
from pathlib import Path
import shutil

from ..reference_capture.overlay import ROOT, verify_inputs


HERE = Path(__file__).resolve().parent
SOURCE = 'nvn_vk.cpp'
PINNED_SHA256 = 'b4f2ce86e9e02cdc5f980e0d4bd0caad07f55994fdc29dc0b232c481dbdf4cbc'
NATIVE_PREPARE = """
namespace {

bool presenter_wanted();

struct PreparedColor {
    uint64_t frame;
    uint64_t source;
    GpuImage image;
};

native_presentation::DeviceRenderer native_renderer;
std::optional<PreparedColor> prepared_color;

void release_prepared_color() {
    native_presentation::prepared_frame.store(0, std::memory_order_release);
    native_presentation::prepared_source.store(0, std::memory_order_relaxed);
    native_presentation::prepared_projection = {};
    native_presentation::prepared_deformation.reset();
    prepared_color.reset();
}

bool native_output_ready() {
    if (!g_device || !g_swapchain || plat::headless() || plat::window_minimized() ||
        async_gpu() || ffx_fg_on() || framegen_wanted() || presenter_wanted() ||
        (g_sc_format != VK_FORMAT_R8G8B8A8_UNORM && g_sc_format != VK_FORMAT_B8G8R8A8_UNORM))
        return false;
    VkFormatProperties source_support{}, target_support{};
    p_vkGetPhysicalDeviceFormatProperties(g_physical, VK_FORMAT_R8G8B8A8_UNORM, &source_support);
    p_vkGetPhysicalDeviceFormatProperties(g_physical, g_sc_format, &target_support);
    constexpr auto source_flags = VK_FORMAT_FEATURE_BLIT_SRC_BIT |
                                  VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    return (source_support.optimalTilingFeatures & source_flags) == source_flags &&
           (target_support.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_DST_BIT);
}

void prewarm_native_renderer(uint64_t frame) {
    static bool tried = false;
    constexpr uint64_t lead = 30;
    const auto& window = native_capture::live::frame_window();
    if (tried || !native_presentation::prewarm_enabled() || !window.first || frame >= window.first ||
        window.first - frame > lead || !native_output_ready()) return;
    tried = true;
    const auto started = native_presentation::monotonic_ns();
    const NativeScenePresentDevice context{g_physical, g_device, g_queue, g_family};
    bool ready;
    {
        std::lock_guard lock(g_queue_mx);
        ready = native_renderer.prepare(context);
    }
    log("native scene prewarm %llu %d %llu", static_cast<unsigned long long>(frame), ready ? 1 : 0,
        static_cast<unsigned long long>(native_presentation::monotonic_ns() - started));
}

bool prepare_native_color(uint64_t frame, uint64_t source) {
    if (prepared_color) {
        if (prepared_color->frame == frame)
            return prepared_color->source == source;
        release_prepared_color();
    }
    auto scene = native_presentation::frames.take(source);
    if (!scene || !native_output_ready())
        return false;
    const auto started = scene->published_ns ? native_presentation::monotonic_ns() : 0;

    const NativeScenePresentDevice context{g_physical, g_device, g_queue, g_family};
    NativeScenePresentImage output{};
    int32_t status;
    {
        std::lock_guard queue_lock(g_queue_mx);
        status = native_renderer.render_frame(context, *scene, output);
    }
    if (status != NATIVE_SCENE_LIVE_OK) {
        log("native scene present render failed for source %llu (%d)", (unsigned long long)source, status);
        return false;
    }
    GpuImage image;
    image.image = output.image;
    image.width = output.extent.width;
    image.height = output.extent.height;
    image.format = output.format;
    image.layout = output.layout;
    prepared_color.emplace(PreparedColor{frame, source, image});
    native_presentation::prepared_projection = scene->camera;
    native_presentation::prepared_deformation = scene->deformation;
    native_presentation::prepared_source.store(source, std::memory_order_relaxed);
    native_presentation::prepared_frame.store(frame, std::memory_order_release);
    if (started) {
        using Word = unsigned long long;
        log("native scene prepare timing %llu %llu %llu %llu %llu", Word(source), Word(frame),
            Word(scene->published_ns), Word(started), Word(native_presentation::monotonic_ns()));
    }
    return true;
}

class BackgroundPreparation {
public:
    void schedule(uint64_t source) {
        {
            std::lock_guard lock(mutex_);
            if (source <= pending_) return;
            pending_ = source;
        }
        changed_.notify_one();
    }

private:
    void run(std::stop_token stop) {
        while (!stop.stop_requested()) {
            uint64_t source;
            {
                std::unique_lock lock(mutex_);
                if (!changed_.wait(lock, stop, [&] { return pending_ != 0; })) return;
                source = std::exchange(pending_, 0);
            }
            std::lock_guard gpu_lock(g_gpu);
            const uint64_t now = nx::g_frame.load(std::memory_order_relaxed);
            if (stop.stop_requested() || now < source || now > source + 1 || prepared_color) continue;
            if (prepare_native_color(source + 1, source))
                log("native scene prepared in background from %llu", (unsigned long long)source);
        }
    }

    std::mutex mutex_;
    std::condition_variable_any changed_;
    uint64_t pending_{};
    std::jthread thread_{[this](std::stop_token stop) { run(stop); }};
};

void schedule_native_prepare() {
    if (!native_presentation::prepare_in_background()) return;
    const uint64_t source = nx::g_frame.load(std::memory_order_relaxed);
    if (!native_capture::live::frame_window().contains(source)) return;
    static BackgroundPreparation worker;
    worker.schedule(source);
}

}  // namespace
"""

NATIVE_SOURCE = """    GpuImage native_image;
    uint64_t native_source = 0;
    if (native_presentation::enabled()) {
        const auto id = nx::g_frame.load(std::memory_order_relaxed);
        const uint64_t delay = native_presentation::prepare_before_replay() ? 1 : 0;
        if (id > delay && prepare_native_color(id, id - delay)) {
            native_image = prepared_color->image;
            native_source = prepared_color->source;
            release_prepared_color();
            src = &native_image;
            crop = nullptr;
        } else if (!prepared_color && (!native_presentation::prewarm_enabled() ||
                                         id > native_capture::live::frame_window().last + delay)) {
            native_renderer.close();
        }
    }
"""


def replace(text, anchor, replacement):
    if text.count(anchor) != 1:
        raise ValueError(f'Expected exactly one runtime anchor {anchor!r}')
    return text.replace(anchor, replacement, 1)


def instrument_present(text):
    signature = 'void present_image(const int32_t* crop, Record&& record) {'
    text = replace(text, signature, 'void present_image(const int32_t* crop, Record&& record, uint64_t native_source = 0) {')
    text = replace(text, '    bool drawn = src && present_pass_record',
                   '    bool drawn = !native_source && src && present_pass_record')
    text = replace(text, '    parts.mark(4);', '''    if (native_source && real && r >= 0)
        log("native scene presented frame %llu as %llu", (unsigned long long)native_source,
            (unsigned long long)presents);
    if (real && r >= 0) schedule_native_prepare();
    parts.mark(4);''')
    source_crop = '    if (crop && src) uw_crop(*src, crop, src_crop), crop = src_crop;'
    text = replace(text, source_crop, source_crop + '\n' + NATIVE_SOURCE.rstrip('\n'))
    text = replace(text, '\n    present_image(crop, [&](VkCommandBuffer, bool&) { return src; });\n',
                   '\n    present_image(crop, [&](VkCommandBuffer, bool&) { return src; }, native_source);\n')
    text = replace(text, '                real = false;\n                return src;\n            });',
                   '                real = false;\n                return src;\n            }, native_source);')
    submit_start = 'void gpu_submit(const std::vector<std::shared_ptr<CmdList>>& lists,'
    text = replace(text, submit_start, NATIVE_PREPARE + '\n' + submit_start)
    audit_anchor = '    g_deferred = std::move(deferred);\n    std::lock_guard lk(g_gpu);'
    return replace(text, audit_anchor, audit_anchor + '''
    if (native_presentation::prepare_before_replay()) {
        const auto frame = nx::g_frame.load(std::memory_order_relaxed);
        prewarm_native_renderer(frame);
        if (frame > 1 && prepare_native_color(frame, frame - 1))
            log("native scene prepared before replay frame %llu from %llu", (unsigned long long)frame,
                (unsigned long long)prepared_color->source);
    }
    native_presentation::audit_submit(lists);''')


def generate(exefs, analysis, overlay, *, live_player=False, extras_catalog=None, live_house=False, live_clock=False,
             live_minimap=False, live_foreground=False, live_room=False, live_road_picker=False, live_dialogue=False):
    overlay = overlay.resolve()
    if not overlay.is_relative_to(ROOT / 'private'):
        raise ValueError('Use a private terrain overlay')
    verify_inputs(exefs, analysis, live_base_ground=True)
    mapping_file = overlay / 'mapping.json'
    mapping = json.loads(mapping_file.read_text(encoding='utf-8'))
    if SOURCE in mapping:
        raise ValueError('The terrain overlay already replaces the present source')
    if live_player and (any(name not in mapping for name in ('code_136.cpp', 'code_1241.cpp')) or
                        not all((overlay / name).is_file() for name in ('native_player_live.h', 'live_player_catalog.h'))):
        raise ValueError('Install the player producer hooks and catalog before composing the presentation overlay')
    scene_defines = ['NX_COMPILED_NATIVE_LIVE_PLAYER'] if live_player else []
    if live_house:
        if (any(name not in mapping for name in ('code_131.cpp', 'code_136.cpp', 'code_1241.cpp')) or
                not all((overlay / name).is_file() for name in ('native_house_live.h', 'live_house_catalog.h'))):
            raise ValueError('Install the house producer hooks and catalog before composing the presentation overlay')
        scene_defines.append('NX_COMPILED_NATIVE_LIVE_HOUSE')
    if live_clock:
        if (any(name not in mapping for name in ('code_054.cpp', 'code_055.cpp', 'code_1006.cpp', 'code_1043.cpp')) or
                not all((overlay / name).is_file() for name in ('native_clock_live.h', 'live_clock_catalog.h'))):
            raise ValueError('Install the clock producer hooks and catalog before composing the presentation overlay')
        scene_defines.append('NX_COMPILED_NATIVE_LIVE_CLOCK')
    if live_minimap:
        if (any(name not in mapping for name in ('code_054.cpp', 'code_1008.cpp')) or
                not all((overlay / name).is_file() for name in ('native_minimap_live.h', 'live_minimap_catalog.h'))):
            raise ValueError('Install the minimap producer hooks and catalog before composing the presentation overlay')
        scene_defines.append('NX_COMPILED_NATIVE_LIVE_MINIMAP')
    if live_road_picker:
        if ('code_054.cpp' not in mapping or not all((overlay / name).is_file() for name in (
                'native_road_picker.h', 'live_road_picker_catalog.h'))):
            raise ValueError('Install the Island Designer picker observer and catalog before composing the scene')
        scene_defines.append('NX_COMPILED_NATIVE_LIVE_ROAD_PICKER')
    if live_dialogue:
        if ('code_054.cpp' not in mapping or not all((overlay / name).is_file() for name in (
                'native_dialogue.h', 'live_dialogue_catalog.h'))):
            raise ValueError('Install the dialogue pane observer and catalog before composing the scene')
        scene_defines.append('NX_COMPILED_NATIVE_LIVE_DIALOGUE')
    if live_foreground:
        if 'code_367.cpp' not in mapping or not all((overlay / name).is_file() for name in
                                                   ('native_foreground_live.h', 'live_foreground_catalog.h')):
            raise ValueError('Install the registered foreground producer and catalog before composing the scene')
        scene_defines.append('NX_COMPILED_NATIVE_LIVE_FOREGROUND')
    if live_room:
        if 'code_1241.cpp' not in mapping or not all((overlay / name).is_file() for name in
                                                    ('native_room_live.h', 'live_room_catalog.h')):
            raise ValueError('Install the evaluated room model observer and catalog before composing the scene')
        scene_defines.append('NX_COMPILED_NATIVE_LIVE_ROOM')
    grass = False
    if extras_catalog is not None:
        extra_lines = extras_catalog.read_text(encoding='ascii')
        for key, unit, header, flag in (
            ('river_mesh', 'code_452.cpp', 'native_water_live.h', 'NX_COMPILED_NATIVE_LIVE_RIVER'),
            ('oak_mesh_count', 'code_367.cpp', 'native_tree_live.h', 'NX_COMPILED_NATIVE_LIVE_OAKS'),
        ):
            if f'uint32_t {key} =' in extra_lines:
                if unit not in mapping or not (overlay / header).is_file():
                    raise ValueError(f'Install the {header} producer before composing that scene catalog')
                scene_defines.append(flag)
        if 'uint32_t oak_color = 1;' in extra_lines:
            if 'NX_COMPILED_NATIVE_LIVE_OAKS' not in scene_defines:
                raise ValueError('The oak gradient needs the current registered-tree producer')
            scene_defines.append('NX_COMPILED_NATIVE_LIVE_OAK_COLOR')
        grass = 'uint32_t grass_mesh =' in extra_lines
        if grass:
            scene_defines.append('NX_COMPILED_NATIVE_LIVE_GRASS')
        if 'uint32_t grass_edge_texture =' in extra_lines:
            if not grass:
                raise ValueError('The grass edge atlas needs the grass producer')
            scene_defines.append('NX_COMPILED_NATIVE_LIVE_GRASS_EDGE')
        if 'NativeSceneLiveInstance shore_instances[] =' in extra_lines:
            scene_defines.append('NX_COMPILED_NATIVE_LIVE_SHORE')
        if not any(flag.endswith(('RIVER', 'OAKS', 'GRASS', 'SHORE')) for flag in scene_defines):
            raise ValueError('The extra scene catalog contains no supported live meshes')
    raw = (ROOT / 'private/handoff-camera/staged/runtime/src/nvn' / SOURCE).read_bytes()
    if sha256(raw).hexdigest() != PINNED_SHA256:
        raise ValueError('The staged Vulkan present source differs from the pin')
    text = instrument_present(raw.decode('utf-8').replace('\r\n', '\n'))
    text = replace(text, '#include "nvn_vk.h"',
                   '#include "nvn_vk.h"\n#include "present_device.h"\n#include "present_submits.h"\n'
                   '#include <condition_variable>\n#include <thread>')
    patched = {}
    for name in ('code_446.cpp', 'code_1220.cpp', 'code_1221.cpp', 'code_1245.cpp'):
        source = Path(mapping[name])
        if source.resolve().parent != overlay:
            raise ValueError('The live terrain overlay must own its generated sources')
        original = source.read_text(encoding='utf-8')
        if '#define NX_COMPILED_LIVE_TERRAIN_CATALOG' not in original or 'NX_COMPILED_NATIVE_PRESENT' in original:
            raise ValueError('Generate a new live terrain catalog overlay before adding the present source')
        scene = ''.join(f'#define {flag}\n' for flag in scene_defines) if name == 'code_1245.cpp' else ''
        patched[source] = scene + '#define NX_COMPILED_NATIVE_PRESENT\n' + original
    for name in ('present_channel.h', 'present_device.h', 'present_export.h', 'present_feed.h', 'present_submits.h'):
        shutil.copyfile(HERE / name, overlay / name)
    shutil.copyfile(HERE.parent / 'frame_stream.h', overlay / 'frame_stream.h')
    shutil.copyfile(HERE.parent / 'outdoor_lighting.h', overlay / 'outdoor_lighting.h')
    sky_header = (HERE.parent / 'sky_parameters.h').as_posix()
    (overlay / 'sky_parameters.h').write_text(f'#include "{sky_header}"\n', encoding='ascii')
    channel = (HERE.parent / 'live_channel.h').read_text(encoding='utf-8')
    shared_channel = (HERE.parent / 'windows_channel.h').as_posix()
    (overlay / 'live_channel.h').write_text(channel.replace('#include "windows_channel.h"',
                                                            f'#include "{shared_channel}"'), encoding='utf-8')
    shutil.copyfile(HERE.parent / 'live_probe/present_render.h', overlay / 'present_render.h')
    if extras_catalog is not None:
        (overlay / 'live_scene_extras.h').write_text(extra_lines, encoding='ascii')
    if grass:
        material_source = HERE.parent / 'terrain_material'
        for name in ('native_grass_live.h', 'grass_scene.h'):
            shutil.copyfile(material_source / name, overlay / name)
    for source, original in patched.items():
        source.write_text(original, encoding='utf-8')
    output = overlay / SOURCE
    output.write_text(text, encoding='utf-8')
    mapping[SOURCE] = str(output)
    mapping_file.write_text(json.dumps(mapping, indent=2) + '\n', encoding='utf-8')


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--exefs-main', required=True, type=Path)
    parser.add_argument('--analysis-main', required=True, type=Path)
    parser.add_argument('--terrain-overlay', required=True, type=Path)
    parser.add_argument('--live-player', action='store_true')
    parser.add_argument('--extras-catalog', type=Path)
    args = parser.parse_args()
    try:
        generate(args.exefs_main, args.analysis_main, args.terrain_overlay, live_player=args.live_player,
                 extras_catalog=args.extras_catalog)
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
