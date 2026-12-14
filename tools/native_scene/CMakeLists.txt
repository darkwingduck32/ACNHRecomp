cmake_minimum_required(VERSION 3.20)
project(native_scene_renderer LANGUAGES CXX)

find_path(NATIVE_SCENE_VULKAN_INCLUDE vulkan/vulkan.h REQUIRED
    HINTS "$ENV{VULKAN_SDK}/Include"
          "${CMAKE_CURRENT_SOURCE_DIR}/../../private/third_party/Vulkan-Headers-1.4.357/include")
find_library(NATIVE_SCENE_VULKAN_LOADER NAMES vulkan-1 vulkan
    HINTS "$ENV{VULKAN_SDK}/Lib")
find_program(NATIVE_SCENE_GLSLANG NAMES glslang glslangValidator REQUIRED
    HINTS "$ENV{VULKAN_SDK}/Bin"
          "${CMAKE_CURRENT_SOURCE_DIR}/../../private/third_party/glslang-16.6.0/bin")

set(shader_headers)
function(compile_native_scene_shader source name)
    cmake_parse_arguments(PARSE_ARGV 2 shader "" "" "DEFINES;INCLUDES")
    set(source "${CMAKE_CURRENT_SOURCE_DIR}/${source}")
    set(header "${CMAKE_CURRENT_BINARY_DIR}/${name}_spv.h")
    list(TRANSFORM shader_DEFINES PREPEND "-D")
    list(TRANSFORM shader_INCLUDES PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/")
    add_custom_command(OUTPUT "${header}"
        COMMAND "${NATIVE_SCENE_GLSLANG}" --target-env vulkan1.0 ${shader_DEFINES}
                --vn "${name}_spv" -o "${header}" "${source}"
        DEPENDS "${source}" ${shader_INCLUDES}
        VERBATIM)
    set(shader_headers ${shader_headers} "${header}" PARENT_SCOPE)
endfunction()

compile_native_scene_shader(museum_water.frag museum_water_frag INCLUDES display_color.glsl)

set(lighting_includes outdoor_lighting.glsl display_color.glsl)
set(terrain_vertex_includes drum.glsl terrain_material/terrain_transform.glsl)
set(scene_vertex_includes scene_vertex.glsl ${terrain_vertex_includes})
set(skinnable_vertex_includes vertex_skinning.glsl ${scene_vertex_includes})
set(grass_includes terrain_material/grass_frame.glsl terrain_material/grass_lookup.glsl)
set(drum_define NATIVE_SCENE_STANDALONE_DRUM=1)

compile_native_scene_shader(terrain.vert terrain_vert
    DEFINES ${drum_define} INCLUDES ${scene_vertex_includes})
compile_native_scene_shader(terrain.frag terrain_frag INCLUDES ${lighting_includes})
compile_native_scene_shader(terrain_textured.vert terrain_textured_vert
    DEFINES ${drum_define} INCLUDES ${skinnable_vertex_includes})
compile_native_scene_shader(terrain_textured.frag terrain_textured_frag INCLUDES ${lighting_includes})
compile_native_scene_shader(terrain_grass.vert terrain_grass_vert
    DEFINES ${drum_define} INCLUDES ${terrain_vertex_includes} ${grass_includes})
compile_native_scene_shader(terrain_grass.frag terrain_grass_frag INCLUDES ${lighting_includes} ${grass_includes})
compile_native_scene_shader(sprite.vert sprite_vert)
compile_native_scene_shader(sprite.frag sprite_frag)
compile_native_scene_shader(sky_scatter.comp sky_display_atlas
    DEFINES NATIVE_SCENE_SKY_DISPLAY_ATLAS=1 INCLUDES sky_scatter.glsl)
compile_native_scene_shader(sky_capture/atmosphere.vert sky_atmosphere_vert)
compile_native_scene_shader(sky_capture/sky_tone.vert sky_tone_vert)
compile_native_scene_shader(sky_capture/sky_tone.frag sky_tone_frag INCLUDES display_color.glsl scene_tone.glsl)
compile_native_scene_shader(sky_capture/atmosphere.frag sky_atmosphere_frag
    INCLUDES display_color.glsl sky_capture/park_sky.glsl)
compile_native_scene_shader(sky_capture/park_cloud.vert park_cloud_vert
    INCLUDES sky_capture/park_cloud_uniform.glsl)
compile_native_scene_shader(sky_capture/park_cloud.frag park_cloud_frag
    INCLUDES display_color.glsl sky_capture/park_sky.glsl sky_capture/park_cloud.glsl sky_capture/park_cloud_uniform.glsl)
compile_native_scene_shader(sky_capture/vr_moon.vert vr_moon_vert INCLUDES sky_capture/vr_moon_uniform.glsl)
compile_native_scene_shader(sky_capture/vr_moon.frag vr_moon_frag
    INCLUDES display_color.glsl sky_capture/park_sky.glsl sky_capture/vr_moon_uniform.glsl)

compile_native_scene_shader(water_surface.vert water_surface_vert
    DEFINES ${drum_define} INCLUDES ${scene_vertex_includes})
compile_native_scene_shader(water_surface.frag water_surface_frag INCLUDES ${lighting_includes})
compile_native_scene_shader(furnishing_water.frag furnishing_water_frag
    INCLUDES display_color.glsl furnishing_water_view.glsl)
compile_native_scene_shader(water_surface.frag water_fish_frag
    DEFINES NATIVE_SCENE_WATER_FISH=1 INCLUDES ${lighting_includes})
compile_native_scene_shader(seabed.frag seabed_frag INCLUDES ${lighting_includes})
compile_native_scene_shader(water_surface.frag ocean_frag
    DEFINES NATIVE_SCENE_OCEAN_REFRACTION=1
    INCLUDES ${lighting_includes} furnishing_water_view.glsl)
compile_native_scene_shader(water_surface.frag ocean_fish_frag
    DEFINES NATIVE_SCENE_OCEAN_REFRACTION=1 NATIVE_SCENE_WATER_FISH=1
    INCLUDES ${lighting_includes} furnishing_water_view.glsl)
compile_native_scene_shader(water_fish_depth.vert water_fish_depth_vert
    DEFINES ${drum_define} NATIVE_SCENE_SKINNING=1 NATIVE_SCENE_PALETTE_SET=0 INCLUDES ${skinnable_vertex_includes})
compile_native_scene_shader(terrain_textured.frag terrain_masked_frag
    DEFINES NATIVE_SCENE_MASK_ALPHA=1 INCLUDES ${lighting_includes})
compile_native_scene_shader(emissive.frag emissive_frag INCLUDES display_color.glsl)
compile_native_scene_shader(surface_emission.frag surface_emission_frag INCLUDES ${lighting_includes})
compile_native_scene_shader(surface_emission.frag surface_emission_edge_frag
    DEFINES NATIVE_SCENE_SURFACE_EDGE=1 INCLUDES ${lighting_includes})
compile_native_scene_shader(surface_emission_edge.vert surface_emission_edge_vert
    DEFINES ${drum_define} INCLUDES ${skinnable_vertex_includes})
compile_native_scene_shader(surface_emission_edge.vert surface_emission_edge_skinned_vert
    DEFINES ${drum_define} NATIVE_SCENE_SKINNING=1 INCLUDES ${skinnable_vertex_includes})
compile_native_scene_shader(resident_face.frag resident_face_frag INCLUDES ${lighting_includes})
set(soft_depth_includes ${lighting_includes} house_capture/soft_depth_view.glsl)
compile_native_scene_shader(soft_depth.frag soft_depth_frag
    INCLUDES ${soft_depth_includes} furnishing_particle_lighting.glsl)
compile_native_scene_shader(furnishing_flow.frag furnishing_flow_frag
    INCLUDES ${soft_depth_includes} furnishing_particle_lighting.glsl)
compile_native_scene_shader(furnishing_impact.frag furnishing_ring_frag
    DEFINES NATIVE_SCENE_FURNISHING_RING=1 INCLUDES ${lighting_includes} furnishing_water_view.glsl)
compile_native_scene_shader(furnishing_impact.frag furnishing_splash_frag
    INCLUDES ${soft_depth_includes} furnishing_particle_lighting.glsl)
compile_native_scene_shader(soft_depth.frag mapped_particle_frag DEFINES NATIVE_SCENE_MAPPED_PARTICLE=1
    INCLUDES outdoor_lighting.glsl display_color.glsl house_capture/soft_depth_view.glsl furnishing_particle_lighting.glsl)
compile_native_scene_shader(soft_depth.frag house_entrance_frag
    DEFINES NATIVE_SCENE_HOUSE_ENTRANCE=1 INCLUDES ${soft_depth_includes})
compile_native_scene_shader(wisp.frag wisp_material_frag INCLUDES ${soft_depth_includes})
compile_native_scene_shader(wisp.frag wisp_depth_frag DEFINES NATIVE_SCENE_WISP_DEPTH=1
    INCLUDES ${soft_depth_includes})
compile_native_scene_shader(depth_biased_particle.vert depth_biased_particle_vert
    DEFINES NATIVE_SCENE_STANDALONE_DRUM=1
    INCLUDES scene_vertex.glsl drum.glsl terrain_material/terrain_transform.glsl house_capture/soft_depth_view.glsl)
compile_native_scene_shader(wisp_flame.vert wisp_flame_vert DEFINES ${drum_define}
    INCLUDES ${scene_vertex_includes} house_capture/soft_depth_view.glsl)
compile_native_scene_shader(soft_depth.frag wisp_flame_frag DEFINES NATIVE_SCENE_WISP_FLAME=1
    INCLUDES ${soft_depth_includes} furnishing_particle_lighting.glsl)
compile_native_scene_shader(house_capture/entrance.vert house_entrance_vert
    DEFINES ${drum_define} INCLUDES ${skinnable_vertex_includes} house_capture/soft_depth_view.glsl)
compile_native_scene_shader(house_capture/window.frag house_window_frag INCLUDES ${lighting_includes})
compile_native_scene_shader(room_environment.frag room_environment_frag INCLUDES display_color.glsl)
compile_native_scene_shader(terrain_textured.vert terrain_skinned_vert
    DEFINES ${drum_define} NATIVE_SCENE_SKINNING=1 INCLUDES ${skinnable_vertex_includes})

compile_native_scene_shader(shadow_apply.vert shadow_apply_vert)
compile_native_scene_shader(shadow_apply.frag shadow_apply_frag)
compile_native_scene_shader(shadow_mask.frag shadow_mask_frag)
compile_native_scene_shader(shadow_caster.vert shadow_rigid_vert
    DEFINES ${drum_define} INCLUDES ${skinnable_vertex_includes})
compile_native_scene_shader(shadow_caster.vert shadow_rigid_mask_vert
    DEFINES ${drum_define} NATIVE_SCENE_MASK_ALPHA=1 INCLUDES ${skinnable_vertex_includes})
compile_native_scene_shader(shadow_caster.vert shadow_skin_vert
    DEFINES ${drum_define} NATIVE_SCENE_SKINNING=1 INCLUDES ${skinnable_vertex_includes})
compile_native_scene_shader(shadow_caster.vert shadow_skin_mask_vert
    DEFINES ${drum_define} NATIVE_SCENE_SKINNING=1 NATIVE_SCENE_MASK_ALPHA=1
    INCLUDES ${skinnable_vertex_includes})

compile_native_scene_shader(terrain_foliage.vert terrain_foliage_vert
    DEFINES ${drum_define} INCLUDES ${scene_vertex_includes})
compile_native_scene_shader(terrain_foliage.frag terrain_foliage_frag INCLUDES ${lighting_includes})
compile_native_scene_shader(terrain_grass.frag terrain_grass_detail_frag
    DEFINES NATIVE_GRASS_NORMAL=1 INCLUDES ${grass_includes} ${lighting_includes})

set(grass_edge_defines NATIVE_GRASS_NORMAL=1 NATIVE_GRASS_EDGE=1 ${drum_define})
compile_native_scene_shader(terrain_grass.vert terrain_grass_edge_vert
    DEFINES ${grass_edge_defines} INCLUDES ${terrain_vertex_includes} ${grass_includes})
compile_native_scene_shader(terrain_grass.frag terrain_grass_edge_frag
    DEFINES ${grass_edge_defines} INCLUDES ${grass_includes} ${lighting_includes})

foreach(probe_shader IN ITEMS park_probe_project park_probe_filter park_probe_atmosphere_frag)
    set(probe_stage comp)
    set(probe_source "${probe_shader}")
    if(probe_shader STREQUAL "park_probe_atmosphere_frag")
        set(probe_stage frag)
        set(probe_source park_probe_atmosphere)
    endif()
    set(source "${CMAKE_CURRENT_SOURCE_DIR}/sky_capture/${probe_source}.${probe_stage}")
    set(header "${CMAKE_CURRENT_BINARY_DIR}/${probe_shader}_spv.h")
    add_custom_command(OUTPUT "${header}"
        COMMAND "${NATIVE_SCENE_GLSLANG}" --target-env vulkan1.0 --vn "${probe_shader}_spv" -o "${header}" "${source}"
        DEPENDS "${source}" "${CMAKE_CURRENT_SOURCE_DIR}/sky_capture/park_probe_atlas.glsl"
                           "${CMAKE_CURRENT_SOURCE_DIR}/sky_capture/park_sky.glsl"
        VERBATIM)
    list(APPEND shader_headers "${header}")
endforeach()

foreach(stage IN ITEMS vert frag)
    set(source "${CMAKE_CURRENT_SOURCE_DIR}/sky_capture/park_probe_terrain.${stage}")
    set(header "${CMAKE_CURRENT_BINARY_DIR}/park_probe_terrain_${stage}_spv.h")
    add_custom_command(OUTPUT "${header}"
        COMMAND "${NATIVE_SCENE_GLSLANG}" --target-env vulkan1.0 --vn "park_probe_terrain_${stage}_spv" -o "${header}" "${source}"
        DEPENDS "${source}" "${CMAKE_CURRENT_SOURCE_DIR}/park_atmosphere.glsl" VERBATIM)
    list(APPEND shader_headers "${header}")
endforeach()

foreach(variant IN ITEMS vert skinned_vert frag)
    set(stage vert)
    set(defines -DNATIVE_SCENE_STANDALONE_DRUM=1)
    if(variant STREQUAL "skinned_vert")
        list(APPEND defines -DNATIVE_SCENE_SKINNING=1 -DNATIVE_SCENE_PALETTE_SET=3)
    elseif(variant STREQUAL "frag")
        set(stage frag)
        set(defines)
    endif()
    set(source "${CMAKE_CURRENT_SOURCE_DIR}/park_surface.${stage}")
    set(header "${CMAKE_CURRENT_BINARY_DIR}/park_surface_${variant}_spv.h")
    add_custom_command(OUTPUT "${header}"
        COMMAND "${NATIVE_SCENE_GLSLANG}" --target-env vulkan1.0 ${defines}
                --vn "park_surface_${variant}_spv" -o "${header}" "${source}"
        DEPENDS "${source}" "${CMAKE_CURRENT_SOURCE_DIR}/park_surface_probe.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/park_surface_brdf.glsl"
                "${CMAKE_CURRENT_SOURCE_DIR}/scene_tone.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/park_atmosphere.glsl"
                "${CMAKE_CURRENT_SOURCE_DIR}/display_color.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/vertex_skinning.glsl"
                "${CMAKE_CURRENT_SOURCE_DIR}/scene_vertex.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/drum.glsl"
                "${CMAKE_CURRENT_SOURCE_DIR}/terrain_material/terrain_transform.glsl"
        VERBATIM)
    list(APPEND shader_headers "${header}")
endforeach()

compile_native_scene_shader(sky_capture/room_probe_proxy.vert room_probe_proxy_vert)
compile_native_scene_shader(sky_capture/room_probe_proxy.frag room_probe_proxy_frag)

add_library(native_scene_vulkan STATIC render.cpp sky_capture/park_probe_atlas.cpp
    sky_capture/park_probe_cube.cpp sky_capture/park_probe_cloud.cpp sky_capture/park_probe_terrain.cpp ${shader_headers})
target_compile_features(native_scene_vulkan PUBLIC cxx_std_20)
target_include_directories(native_scene_vulkan
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}"
    PRIVATE "${NATIVE_SCENE_VULKAN_INCLUDE}" "${CMAKE_CURRENT_BINARY_DIR}")
add_executable(native_scene_renderer main.cpp snapshot.cpp)
target_link_libraries(native_scene_renderer PRIVATE native_scene_vulkan)
if(WIN32)
    target_include_directories(native_scene_renderer PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/live_probe")
    target_link_libraries(native_scene_renderer PRIVATE bcrypt)
endif()

option(NATIVE_SCENE_BUILD_VIEWER "Build the optional standalone Win32 Vulkan viewer" OFF)
if(NATIVE_SCENE_BUILD_VIEWER)
    if(NOT WIN32)
        message(FATAL_ERROR "The standalone viewer requires Windows.")
    endif()
    include(FetchContent)
    if(POLICY CMP0135)
        cmake_policy(SET CMP0135 NEW)
    endif()
    set(zstd_source "https://github.com/facebook/zstd/releases/download/v1.5.7/zstd-1.5.7.tar.gz")
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../../private/third_party/zstd-1.5.7.tar.gz")
        set(zstd_source "${CMAKE_CURRENT_SOURCE_DIR}/../../private/third_party/zstd-1.5.7.tar.gz")
    endif()
    set(ZSTD_BUILD_PROGRAMS OFF)
    set(ZSTD_BUILD_SHARED OFF)
    FetchContent_Declare(zstd
        URL "${zstd_source}"
        URL_HASH SHA256=eb33e51f49a15e023950cd7825ca74a4a2b43db8354825ac24fc1b7ee09e6fa3
        SOURCE_SUBDIR build/cmake)
    FetchContent_MakeAvailable(zstd)

    enable_language(C)
    set(nvn_source "${CMAKE_CURRENT_SOURCE_DIR}/../../runtime/src/nvn")
    add_library(native_scene_game_asset STATIC game_asset.cpp game_material.cpp game_minimap.cpp game_world.cpp
        ../maxwell/yaz0_fast.c "${nvn_source}/nvn_tiling.cpp" "${nvn_source}/nvn_bc.cpp" "${nvn_source}/nvn_astc.cpp")
    target_include_directories(native_scene_game_asset PRIVATE "${nvn_source}")
    target_compile_definitions(native_scene_game_asset PRIVATE NX_BC_DECODE_ONLY)
    target_compile_features(native_scene_game_asset PUBLIC cxx_std_20)
    target_link_libraries(native_scene_game_asset PRIVATE libzstd_static)

    add_executable(native_scene_viewer window_main.cpp snapshot.cpp)
    target_include_directories(native_scene_viewer PRIVATE "${NATIVE_SCENE_VULKAN_INCLUDE}" "${CMAKE_CURRENT_SOURCE_DIR}/live_probe")
    target_link_libraries(native_scene_viewer PRIVATE native_scene_vulkan native_scene_game_asset user32 gdi32 bcrypt)
    if(MINGW)
        target_link_options(native_scene_viewer PRIVATE -municode)
    endif()
endif()

if(NATIVE_SCENE_VULKAN_LOADER)
    target_link_libraries(native_scene_vulkan PRIVATE "${NATIVE_SCENE_VULKAN_LOADER}")
elseif(MSVC)
    # A Windows graphics driver provides vulkan-1.dll even without the SDK import library.
    set(import_library "${CMAKE_CURRENT_BINARY_DIR}/native_vulkan.lib")
    set(exports "${CMAKE_CURRENT_SOURCE_DIR}/vulkan-1.def")
    add_custom_command(OUTPUT "${import_library}"
        COMMAND "${CMAKE_AR}" /NOLOGO "/DEF:${exports}"
                "/MACHINE:${CMAKE_CXX_COMPILER_ARCHITECTURE_ID}" "/OUT:${import_library}"
        DEPENDS "${exports}"
        VERBATIM)
    add_custom_target(native_vulkan_import DEPENDS "${import_library}")
    add_dependencies(native_scene_vulkan native_vulkan_import)
    target_link_libraries(native_scene_vulkan PRIVATE "${import_library}")
else()
    message(FATAL_ERROR "Vulkan loader library not found. Set NATIVE_SCENE_VULKAN_LOADER.")
endif()

option(NATIVE_SCENE_BUILD_TESTS "Build the native renderer API regression" OFF)
if(NATIVE_SCENE_BUILD_TESTS)
    enable_testing()
    if(TARGET native_scene_game_asset)
        add_executable(native_scene_game_material_test test_game_material.cpp)
        target_link_libraries(native_scene_game_material_test PRIVATE native_scene_game_asset)
        add_test(NAME native_scene_game_material COMMAND native_scene_game_material_test)
    endif()
    find_package(Threads REQUIRED)
    add_executable(native_scene_clock_test feedback/frame_clock_test.cpp)
    target_compile_features(native_scene_clock_test PRIVATE cxx_std_20)
    target_link_libraries(native_scene_clock_test PRIVATE Threads::Threads)
    add_test(NAME native_scene_clock COMMAND native_scene_clock_test)
    add_executable(native_scene_stream_test test_frame_stream.cpp)
    target_compile_features(native_scene_stream_test PRIVATE cxx_std_20)
    target_include_directories(native_scene_stream_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/live_probe")
    add_test(NAME native_scene_stream COMMAND native_scene_stream_test)
    add_executable(native_scene_playback_test test_viewer_playback.cpp)
    target_compile_features(native_scene_playback_test PRIVATE cxx_std_20)
    target_include_directories(native_scene_playback_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/live_probe")
    add_test(NAME native_scene_playback COMMAND native_scene_playback_test)
    add_executable(native_scene_minimap_window_test hud_capture/test_minimap_window.cpp)
    target_compile_features(native_scene_minimap_window_test PRIVATE cxx_std_20)
    add_test(NAME native_scene_minimap_window COMMAND native_scene_minimap_window_test)
    if(WIN32)
        add_executable(native_scene_channel_test test_live_channel.cpp)
        target_compile_features(native_scene_channel_test PRIVATE cxx_std_20)
        target_include_directories(native_scene_channel_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/live_probe")
        add_test(NAME native_scene_channel COMMAND native_scene_channel_test)
    endif()
    add_executable(native_scene_backend_test test_render_backend.cpp)
    target_link_libraries(native_scene_backend_test PRIVATE native_scene_vulkan)
    if(WIN32)
        target_link_libraries(native_scene_backend_test PRIVATE user32 gdi32)
    endif()
    add_test(NAME native_scene_backend COMMAND native_scene_backend_test)
    add_executable(native_scene_handoff_test test_vulkan_handoff.cpp)
    target_include_directories(native_scene_handoff_test PRIVATE "${NATIVE_SCENE_VULKAN_INCLUDE}")
    target_link_libraries(native_scene_handoff_test PRIVATE native_scene_vulkan)
    add_test(NAME native_scene_handoff COMMAND native_scene_handoff_test)
endif()

option(NATIVE_SCENE_BUILD_LIVE_PROBE "Build the optional Windows live renderer diagnostic DLL" OFF)
if(NATIVE_SCENE_BUILD_LIVE_PROBE)
    if(NOT WIN32)
        message(FATAL_ERROR "The live native scene diagnostic DLL requires Windows.")
    endif()
    add_library(native_scene_live SHARED live_probe/live_render.cpp snapshot.cpp)
    target_compile_definitions(native_scene_live PRIVATE NATIVE_SCENE_LIVE_BUILD)
    target_include_directories(native_scene_live PRIVATE "${NATIVE_SCENE_VULKAN_INCLUDE}")
    target_link_libraries(native_scene_live PRIVATE native_scene_vulkan)
    if(NATIVE_SCENE_BUILD_TESTS)
        add_executable(native_scene_live_test live_probe/test_live_render.cpp)
        target_compile_features(native_scene_live_test PRIVATE cxx_std_20)
        add_dependencies(native_scene_live_test native_scene_live)
        add_test(NAME native_scene_live COMMAND native_scene_live_test "$<TARGET_FILE:native_scene_live>")
    endif()
endif()
