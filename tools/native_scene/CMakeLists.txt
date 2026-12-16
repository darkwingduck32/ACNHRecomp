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
set(lighting_deps "${CMAKE_CURRENT_SOURCE_DIR}/outdoor_lighting.glsl"
                  "${CMAKE_CURRENT_SOURCE_DIR}/display_color.glsl")
foreach(shader IN ITEMS terrain terrain_textured terrain_grass sprite)
    foreach(stage IN ITEMS vert frag)
        set(source "${CMAKE_CURRENT_SOURCE_DIR}/${shader}.${stage}")
        set(header "${CMAKE_CURRENT_BINARY_DIR}/${shader}_${stage}_spv.h")
        set(shader_defines)
        set(shader_deps "${source}")
        if(stage STREQUAL "vert" AND NOT shader STREQUAL "sprite")
            set(shader_defines -DNATIVE_SCENE_STANDALONE_DRUM=1)
            list(APPEND shader_deps "${CMAKE_CURRENT_SOURCE_DIR}/drum.glsl")
        endif()
        if(stage STREQUAL "frag" AND NOT shader STREQUAL "sprite")
            list(APPEND shader_deps ${lighting_deps})
        endif()
        if(shader STREQUAL "terrain_grass")
            list(APPEND shader_deps "${CMAKE_CURRENT_SOURCE_DIR}/terrain_material/grass_frame.glsl"
                                   "${CMAKE_CURRENT_SOURCE_DIR}/terrain_material/grass_lookup.glsl")
        endif()
        add_custom_command(OUTPUT "${header}"
            COMMAND "${NATIVE_SCENE_GLSLANG}" --target-env vulkan1.0
                    ${shader_defines} --vn "${shader}_${stage}_spv" -o "${header}" "${source}"
            DEPENDS ${shader_deps}
            VERBATIM)
        list(APPEND shader_headers "${header}")
    endforeach()
endforeach()

set(water_vert "${CMAKE_CURRENT_BINARY_DIR}/water_surface_vert_spv.h")
set(water_frag "${CMAKE_CURRENT_BINARY_DIR}/water_surface_frag_spv.h")
add_custom_command(OUTPUT "${water_vert}"
    COMMAND "${NATIVE_SCENE_GLSLANG}" --target-env vulkan1.0 -DNATIVE_SCENE_STANDALONE_DRUM=1 -DNATIVE_SCENE_WATER=1
            --vn water_surface_vert_spv -o "${water_vert}" "${CMAKE_CURRENT_SOURCE_DIR}/terrain.vert"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/terrain.vert" "${CMAKE_CURRENT_SOURCE_DIR}/drum.glsl"
    VERBATIM)
add_custom_command(OUTPUT "${water_frag}"
    COMMAND "${NATIVE_SCENE_GLSLANG}" --target-env vulkan1.0 --vn water_surface_frag_spv
            -o "${water_frag}" "${CMAKE_CURRENT_SOURCE_DIR}/water_surface.frag"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/water_surface.frag" ${lighting_deps}
    VERBATIM)
list(APPEND shader_headers "${water_vert}" "${water_frag}")
set(ocean_vert "${CMAKE_CURRENT_BINARY_DIR}/ocean_surface_vert_spv.h")
add_custom_command(OUTPUT "${ocean_vert}"
    COMMAND "${NATIVE_SCENE_GLSLANG}" --target-env vulkan1.0 -DNATIVE_SCENE_STANDALONE_DRUM=1 -DNATIVE_SCENE_WATER=1
            -DNATIVE_SCENE_OCEAN_VERTEX=1 --vn ocean_surface_vert_spv
            -o "${ocean_vert}" "${CMAKE_CURRENT_SOURCE_DIR}/terrain.vert"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/terrain.vert" "${CMAKE_CURRENT_SOURCE_DIR}/drum.glsl"
    VERBATIM)
list(APPEND shader_headers "${ocean_vert}")
set(water_fish_frag "${CMAKE_CURRENT_BINARY_DIR}/water_fish_frag_spv.h")
set(water_fish_depth_vert "${CMAKE_CURRENT_BINARY_DIR}/water_fish_depth_vert_spv.h")
add_custom_command(OUTPUT "${water_fish_frag}"
    COMMAND "${NATIVE_SCENE_GLSLANG}" --target-env vulkan1.0 -DNATIVE_SCENE_WATER_FISH=1
            --vn water_fish_frag_spv -o "${water_fish_frag}" "${CMAKE_CURRENT_SOURCE_DIR}/water_surface.frag"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/water_surface.frag" ${lighting_deps}
    VERBATIM)
add_custom_command(OUTPUT "${water_fish_depth_vert}"
    COMMAND "${NATIVE_SCENE_GLSLANG}" --target-env vulkan1.0 -DNATIVE_SCENE_STANDALONE_DRUM=1
            -DNATIVE_SCENE_SKINNING=1 -DNATIVE_SCENE_PALETTE_SET=0
            --vn water_fish_depth_vert_spv -o "${water_fish_depth_vert}" "${CMAKE_CURRENT_SOURCE_DIR}/water_fish_depth.vert"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/water_fish_depth.vert" "${CMAKE_CURRENT_SOURCE_DIR}/vertex_skinning.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/scene_vertex.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/drum.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/terrain_material/terrain_transform.glsl"
    VERBATIM)
list(APPEND shader_headers "${water_fish_frag}" "${water_fish_depth_vert}")

set(stock_water_deps "${CMAKE_CURRENT_SOURCE_DIR}/stock_water.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/scene_tone.glsl"
    "${CMAKE_CURRENT_SOURCE_DIR}/park_atmosphere.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/park_surface_probe.glsl"
    "${CMAKE_CURRENT_SOURCE_DIR}/park_surface_brdf.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/display_color.glsl"
    "${CMAKE_CURRENT_SOURCE_DIR}/directional_shadow.glsl")
foreach(river_shader IN ITEMS river_surface river_fish river_surface_stock river_fish_stock
                            river_surface_stock_shadow river_fish_stock_shadow)
    set(header "${CMAKE_CURRENT_BINARY_DIR}/${river_shader}_frag_spv.h")
    set(defines -DNATIVE_SCENE_RIVER_WAVES=1)
    if(river_shader MATCHES "^river_fish")
        list(APPEND defines -DNATIVE_SCENE_WATER_FISH=1)
    endif()
    if(river_shader MATCHES "_stock")
        list(APPEND defines -DNATIVE_SCENE_STOCK_WATER=1)
    endif()
    if(river_shader MATCHES "_shadow$")
        list(APPEND defines -DNATIVE_SCENE_MATERIAL_SHADOWS=1)
    endif()
    add_custom_command(OUTPUT "${header}"
        COMMAND "${NATIVE_SCENE_GLSLANG}" --target-env vulkan1.0 ${defines} --vn "${river_shader}_frag_spv"
                -o "${header}" "${CMAKE_CURRENT_SOURCE_DIR}/water_surface.frag"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/water_surface.frag"
                "${CMAKE_CURRENT_SOURCE_DIR}/furnishing_water_view.glsl" ${lighting_deps} ${stock_water_deps}
        VERBATIM)
    list(APPEND shader_headers "${header}")
endforeach()
foreach(ocean_shader IN ITEMS ocean ocean_fish ocean_translucent ocean_stock ocean_fish_stock ocean_translucent_stock
                            ocean_stock_shadow ocean_fish_stock_shadow ocean_translucent_stock_shadow)
    set(header "${CMAKE_CURRENT_BINARY_DIR}/${ocean_shader}_frag_spv.h")
    set(ocean_defines -DNATIVE_SCENE_OCEAN_REFRACTION=1)
    if(ocean_shader MATCHES "^ocean_fish")
        list(APPEND ocean_defines -DNATIVE_SCENE_WATER_FISH=1)
    elseif(ocean_shader MATCHES "^ocean_translucent")
        list(APPEND ocean_defines -DNATIVE_SCENE_OCEAN_TRANSLUCENT=1)
    endif()
    if(ocean_shader MATCHES "_stock")
        list(APPEND ocean_defines -DNATIVE_SCENE_STOCK_WATER=1)
    endif()
    if(ocean_shader MATCHES "_shadow$")
        list(APPEND ocean_defines -DNATIVE_SCENE_MATERIAL_SHADOWS=1)
    endif()
    add_custom_command(OUTPUT "${header}"
        COMMAND "${NATIVE_SCENE_GLSLANG}" --target-env vulkan1.0 ${ocean_defines}
                --vn "${ocean_shader}_frag_spv" -o "${header}" "${CMAKE_CURRENT_SOURCE_DIR}/water_surface.frag"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/water_surface.frag"
                "${CMAKE_CURRENT_SOURCE_DIR}/furnishing_water_view.glsl" ${lighting_deps} ${stock_water_deps}
        VERBATIM)
    list(APPEND shader_headers "${header}")
endforeach()
set(museum_water_frag "${CMAKE_CURRENT_BINARY_DIR}/museum_water_frag_spv.h")
add_custom_command(OUTPUT "${museum_water_frag}"
    COMMAND "${NATIVE_SCENE_GLSLANG}" --target-env vulkan1.0 --vn museum_water_frag_spv
            -o "${museum_water_frag}" "${CMAKE_CURRENT_SOURCE_DIR}/museum_water.frag"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/museum_water.frag" "${CMAKE_CURRENT_SOURCE_DIR}/display_color.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/park_indoor_scene.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/park_surface_probe.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/park_surface_brdf.glsl"
    VERBATIM)
list(APPEND shader_headers "${museum_water_frag}")

set(furnishing_water_frag "${CMAKE_CURRENT_BINARY_DIR}/furnishing_water_frag_spv.h")
add_custom_command(OUTPUT "${furnishing_water_frag}"
    COMMAND "${NATIVE_SCENE_GLSLANG}" --target-env vulkan1.0 --vn furnishing_water_frag_spv
            -o "${furnishing_water_frag}" "${CMAKE_CURRENT_SOURCE_DIR}/furnishing_water.frag"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/furnishing_water.frag" "${CMAKE_CURRENT_SOURCE_DIR}/display_color.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/furnishing_water_view.glsl"
    VERBATIM)
list(APPEND shader_headers "${furnishing_water_frag}")

set(masked_source "${CMAKE_CURRENT_SOURCE_DIR}/terrain_textured.frag")
set(masked_header "${CMAKE_CURRENT_BINARY_DIR}/terrain_masked_frag_spv.h")
add_custom_command(OUTPUT "${masked_header}"
    COMMAND "${NATIVE_SCENE_GLSLANG}" --target-env vulkan1.0 -DNATIVE_SCENE_MASK_ALPHA=1
            --vn terrain_masked_frag_spv -o "${masked_header}" "${masked_source}"
    DEPENDS "${masked_source}" ${lighting_deps}
    VERBATIM)
list(APPEND shader_headers "${masked_header}")

set(furnishing_masked_header "${CMAKE_CURRENT_BINARY_DIR}/furnishing_masked_frag_spv.h")
add_custom_command(OUTPUT "${furnishing_masked_header}"
    COMMAND "${NATIVE_SCENE_GLSLANG}" --target-env vulkan1.0 -DNATIVE_SCENE_MASK_ALPHA=1
            -DNATIVE_SCENE_FURNISHING_MASK=1 --vn furnishing_masked_frag_spv
            -o "${furnishing_masked_header}" "${masked_source}"
    DEPENDS "${masked_source}" ${lighting_deps}
    VERBATIM)
list(APPEND shader_headers "${furnishing_masked_header}")

set(seabed_frag "${CMAKE_CURRENT_BINARY_DIR}/seabed_frag_spv.h")
add_custom_command(OUTPUT "${seabed_frag}"
    COMMAND "${NATIVE_SCENE_GLSLANG}" --target-env vulkan1.0 --vn seabed_frag_spv
            -o "${seabed_frag}" "${CMAKE_CURRENT_SOURCE_DIR}/seabed.frag"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/seabed.frag" ${lighting_deps}
    VERBATIM)
list(APPEND shader_headers "${seabed_frag}")
set(seabed_stock_frag "${CMAKE_CURRENT_BINARY_DIR}/seabed_stock_frag_spv.h")
add_custom_command(OUTPUT "${seabed_stock_frag}"
    COMMAND "${NATIVE_SCENE_GLSLANG}" --target-env vulkan1.0 -DNATIVE_SCENE_STOCK_SEABED=1 --vn seabed_stock_frag_spv
            -o "${seabed_stock_frag}" "${CMAKE_CURRENT_SOURCE_DIR}/seabed.frag"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/seabed.frag" ${lighting_deps}
    VERBATIM)
list(APPEND shader_headers "${seabed_stock_frag}")

set(emissive_frag "${CMAKE_CURRENT_BINARY_DIR}/emissive_frag_spv.h")
add_custom_command(OUTPUT "${emissive_frag}"
    COMMAND "${NATIVE_SCENE_GLSLANG}" --target-env vulkan1.0 --vn emissive_frag_spv
            -o "${emissive_frag}" "${CMAKE_CURRENT_SOURCE_DIR}/emissive.frag"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/emissive.frag" "${CMAKE_CURRENT_SOURCE_DIR}/display_color.glsl"
    VERBATIM)
list(APPEND shader_headers "${emissive_frag}")

set(surface_emission_frag "${CMAKE_CURRENT_BINARY_DIR}/surface_emission_frag_spv.h")
add_custom_command(OUTPUT "${surface_emission_frag}"
    COMMAND "${NATIVE_SCENE_GLSLANG}" --target-env vulkan1.0 --vn surface_emission_frag_spv
            -o "${surface_emission_frag}" "${CMAKE_CURRENT_SOURCE_DIR}/surface_emission.frag"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/surface_emission.frag" ${lighting_deps}
    VERBATIM)
list(APPEND shader_headers "${surface_emission_frag}")

set(surface_cutout_frag "${CMAKE_CURRENT_BINARY_DIR}/surface_emission_cutout_frag_spv.h")
add_custom_command(OUTPUT "${surface_cutout_frag}"
    COMMAND "${NATIVE_SCENE_GLSLANG}" --target-env vulkan1.0 -DNATIVE_SCENE_SURFACE_CUTOUT=1
            --vn surface_emission_cutout_frag_spv -o "${surface_cutout_frag}" "${CMAKE_CURRENT_SOURCE_DIR}/surface_emission.frag"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/surface_emission.frag" ${lighting_deps}
    VERBATIM)
list(APPEND shader_headers "${surface_cutout_frag}")

set(surface_edge_frag "${CMAKE_CURRENT_BINARY_DIR}/surface_emission_edge_frag_spv.h")
add_custom_command(OUTPUT "${surface_edge_frag}"
    COMMAND "${NATIVE_SCENE_GLSLANG}" --target-env vulkan1.0 -DNATIVE_SCENE_SURFACE_EDGE=1
            --vn surface_emission_edge_frag_spv -o "${surface_edge_frag}" "${CMAKE_CURRENT_SOURCE_DIR}/surface_emission.frag"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/surface_emission.frag" ${lighting_deps}
    VERBATIM)
list(APPEND shader_headers "${surface_edge_frag}")

set(resident_face_frag "${CMAKE_CURRENT_BINARY_DIR}/resident_face_frag_spv.h")
add_custom_command(OUTPUT "${resident_face_frag}"
    COMMAND "${NATIVE_SCENE_GLSLANG}" --target-env vulkan1.0 --vn resident_face_frag_spv
            -o "${resident_face_frag}" "${CMAKE_CURRENT_SOURCE_DIR}/resident_face.frag"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/resident_face.frag" ${lighting_deps}
    VERBATIM)
list(APPEND shader_headers "${resident_face_frag}")

set(soft_depth_frag "${CMAKE_CURRENT_BINARY_DIR}/soft_depth_frag_spv.h")
add_custom_command(OUTPUT "${soft_depth_frag}"
    COMMAND "${NATIVE_SCENE_GLSLANG}" --target-env vulkan1.0 --vn soft_depth_frag_spv
            -o "${soft_depth_frag}" "${CMAKE_CURRENT_SOURCE_DIR}/soft_depth.frag"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/soft_depth.frag" ${lighting_deps} "${CMAKE_CURRENT_SOURCE_DIR}/house_capture/soft_depth_view.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/furnishing_particle_lighting.glsl"
    VERBATIM)
list(APPEND shader_headers "${soft_depth_frag}")
set(furnishing_flow_frag "${CMAKE_CURRENT_BINARY_DIR}/furnishing_flow_frag_spv.h")
add_custom_command(OUTPUT "${furnishing_flow_frag}"
    COMMAND "${NATIVE_SCENE_GLSLANG}" --target-env vulkan1.0 --vn furnishing_flow_frag_spv
            -o "${furnishing_flow_frag}" "${CMAKE_CURRENT_SOURCE_DIR}/furnishing_flow.frag"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/furnishing_flow.frag" "${CMAKE_CURRENT_SOURCE_DIR}/outdoor_lighting.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/display_color.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/house_capture/soft_depth_view.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/furnishing_particle_lighting.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/fountain_jet.glsl"
    VERBATIM)
list(APPEND shader_headers "${furnishing_flow_frag}")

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

compile_native_scene_shader(surface_emission_edge.vert fountain_jet_vert
    DEFINES NATIVE_SCENE_FOUNTAIN_JET=1 NATIVE_SCENE_STANDALONE_DRUM=1
    INCLUDES vertex_skinning.glsl scene_vertex.glsl drum.glsl fountain_jet.glsl)
compile_native_scene_shader(furnishing_impact.frag furnishing_ring_frag
    DEFINES NATIVE_SCENE_FURNISHING_RING=1 INCLUDES outdoor_lighting.glsl display_color.glsl furnishing_water_view.glsl)
compile_native_scene_shader(furnishing_impact.frag furnishing_splash_frag
    INCLUDES outdoor_lighting.glsl display_color.glsl house_capture/soft_depth_view.glsl furnishing_particle_lighting.glsl)

compile_native_scene_shader(shoreline_foam.vert shoreline_foam_vert INCLUDES drum.glsl)
compile_native_scene_shader(shoreline_foam.frag shoreline_foam_frag INCLUDES display_color.glsl)

compile_native_scene_shader(waterfall.vert waterfall_vert
    INCLUDES scene_vertex.glsl terrain_material/terrain_transform.glsl drum.glsl)
compile_native_scene_shader(waterfall.frag waterfall_frag
    INCLUDES outdoor_lighting.glsl display_color.glsl park_surface_brdf.glsl)
compile_native_scene_shader(waterfall.vert riverbed_vert DEFINES NATIVE_SCENE_RIVERBED=1
    INCLUDES scene_vertex.glsl terrain_material/terrain_transform.glsl drum.glsl)
compile_native_scene_shader(riverbed.frag riverbed_frag
    INCLUDES outdoor_lighting.glsl display_color.glsl park_surface_brdf.glsl)

compile_native_scene_shader(furnishing_gradient.frag furnishing_gradient_frag
    INCLUDES outdoor_lighting.glsl display_color.glsl)

compile_native_scene_shader(view_glass.frag view_glass_frag
    INCLUDES outdoor_lighting.glsl display_color.glsl house_capture/soft_depth_view.glsl)

compile_native_scene_shader(underwater_ring.frag underwater_ring_frag INCLUDES ${lighting_deps})
compile_native_scene_shader(soft_depth.frag mapped_particle_frag DEFINES NATIVE_SCENE_MAPPED_PARTICLE=1
    INCLUDES outdoor_lighting.glsl display_color.glsl house_capture/soft_depth_view.glsl furnishing_particle_lighting.glsl)
compile_native_scene_shader(soft_depth.frag house_entrance_frag
    DEFINES NATIVE_SCENE_HOUSE_ENTRANCE=1 INCLUDES outdoor_lighting.glsl display_color.glsl house_capture/soft_depth_view.glsl)
compile_native_scene_shader(wisp.frag wisp_material_frag
    INCLUDES outdoor_lighting.glsl display_color.glsl house_capture/soft_depth_view.glsl)
compile_native_scene_shader(wisp.frag wisp_depth_frag DEFINES NATIVE_SCENE_WISP_DEPTH=1
    INCLUDES outdoor_lighting.glsl display_color.glsl house_capture/soft_depth_view.glsl)
compile_native_scene_shader(depth_biased_particle.vert depth_biased_particle_vert
    DEFINES NATIVE_SCENE_STANDALONE_DRUM=1
    INCLUDES scene_vertex.glsl drum.glsl terrain_material/terrain_transform.glsl house_capture/soft_depth_view.glsl)
compile_native_scene_shader(wisp_flame.vert wisp_flame_vert DEFINES NATIVE_SCENE_STANDALONE_DRUM=1
    INCLUDES scene_vertex.glsl drum.glsl terrain_material/terrain_transform.glsl house_capture/soft_depth_view.glsl)
compile_native_scene_shader(soft_depth.frag wisp_flame_frag DEFINES NATIVE_SCENE_WISP_FLAME=1
    INCLUDES outdoor_lighting.glsl display_color.glsl house_capture/soft_depth_view.glsl furnishing_particle_lighting.glsl)
compile_native_scene_shader(house_capture/entrance.vert house_entrance_vert
    DEFINES NATIVE_SCENE_STANDALONE_DRUM=1
    INCLUDES vertex_skinning.glsl scene_vertex.glsl drum.glsl terrain_material/terrain_transform.glsl house_capture/soft_depth_view.glsl)
compile_native_scene_shader(house_capture/window.frag house_window_frag INCLUDES outdoor_lighting.glsl display_color.glsl)
compile_native_scene_shader(room_environment.frag room_environment_frag INCLUDES display_color.glsl)
compile_native_scene_shader(sky_scatter.comp sky_display_atlas
    DEFINES NATIVE_SCENE_SKY_DISPLAY_ATLAS=1 INCLUDES sky_scatter.glsl)
compile_native_scene_shader(sky_capture/atmosphere.vert sky_atmosphere_vert)
compile_native_scene_shader(sky_capture/sky_tone.vert sky_tone_vert)
compile_native_scene_shader(sky_capture/sky_tone.frag sky_tone_frag INCLUDES display_color.glsl scene_tone.glsl)
compile_native_scene_shader(camera_filter.frag camera_filter_frag)
compile_native_scene_shader(park_indoor_surface.frag park_indoor_surface_frag
                            INCLUDES display_color.glsl park_surface_probe.glsl park_surface_brdf.glsl scene_tone.glsl room_shade.glsl park_indoor_scene.glsl)
compile_native_scene_shader(park_surface.vert park_indoor_skylight_vert
    DEFINES NATIVE_SCENE_STANDALONE_DRUM=1 NATIVE_SCENE_INDOOR_SKYLIGHT=1
    INCLUDES vertex_skinning.glsl scene_vertex.glsl drum.glsl)
compile_native_scene_shader(park_indoor_surface.frag park_indoor_skylight_frag
    DEFINES NATIVE_SCENE_INDOOR_SKYLIGHT=1
    INCLUDES display_color.glsl park_surface_probe.glsl park_surface_brdf.glsl scene_tone.glsl room_shade.glsl park_indoor_scene.glsl)
compile_native_scene_shader(park_surface.vert park_indoor_light_mask_vert
    DEFINES NATIVE_SCENE_STANDALONE_DRUM=1 NATIVE_SCENE_INDOOR_LIGHT_MASK=1
    INCLUDES vertex_skinning.glsl scene_vertex.glsl drum.glsl)
compile_native_scene_shader(park_indoor_surface.frag park_indoor_light_mask_frag
    DEFINES NATIVE_SCENE_INDOOR_LIGHT_MASK=1
    INCLUDES display_color.glsl park_surface_probe.glsl park_surface_brdf.glsl scene_tone.glsl room_shade.glsl park_indoor_scene.glsl)
compile_native_scene_shader(park_grass.vert park_grass_vert
    INCLUDES scene_vertex.glsl drum.glsl terrain_material/terrain_transform.glsl terrain_material/grass_lookup.glsl
             park_indoor_scene.glsl park_grass_material.glsl)
compile_native_scene_shader(park_grass.frag park_grass_frag
    INCLUDES display_color.glsl park_surface_probe.glsl park_surface_brdf.glsl room_shade.glsl
             park_indoor_scene.glsl park_grass_material.glsl)
compile_native_scene_shader(sky_capture/atmosphere.frag sky_atmosphere_frag
    INCLUDES display_color.glsl sky_capture/park_sky.glsl)
compile_native_scene_shader(sky_capture/park_cloud.vert park_cloud_vert
    INCLUDES sky_capture/park_cloud_uniform.glsl)
compile_native_scene_shader(sky_capture/park_cloud.frag park_cloud_frag
    INCLUDES display_color.glsl sky_capture/park_sky.glsl sky_capture/park_cloud.glsl sky_capture/park_cloud_uniform.glsl)
compile_native_scene_shader(sky_capture/vr_moon.vert vr_moon_vert INCLUDES sky_capture/vr_moon_uniform.glsl)
compile_native_scene_shader(sky_capture/vr_moon.frag vr_moon_frag
    INCLUDES display_color.glsl sky_capture/park_sky.glsl sky_capture/vr_moon_uniform.glsl)


set(surface_edge_source "${CMAKE_CURRENT_SOURCE_DIR}/surface_emission_edge.vert")
set(surface_edge_vertex_deps "${CMAKE_CURRENT_SOURCE_DIR}/vertex_skinning.glsl"
    "${CMAKE_CURRENT_SOURCE_DIR}/scene_vertex.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/drum.glsl"
    "${CMAKE_CURRENT_SOURCE_DIR}/terrain_material/terrain_transform.glsl")
foreach(name IN ITEMS surface_emission_edge_vert surface_emission_edge_skinned_vert)
    set(header "${CMAKE_CURRENT_BINARY_DIR}/${name}_spv.h")
    set(defines -DNATIVE_SCENE_STANDALONE_DRUM=1)
    if(name STREQUAL "surface_emission_edge_skinned_vert")
        list(APPEND defines -DNATIVE_SCENE_SKINNING=1)
    endif()
    add_custom_command(OUTPUT "${header}"
        COMMAND "${NATIVE_SCENE_GLSLANG}" --target-env vulkan1.0 ${defines}
                --vn "${name}_spv" -o "${header}" "${surface_edge_source}"
        DEPENDS "${surface_edge_source}" ${surface_edge_vertex_deps}
        VERBATIM)
    list(APPEND shader_headers "${header}")
endforeach()

set(skinned_source "${CMAKE_CURRENT_SOURCE_DIR}/terrain_textured.vert")
set(skinned_header "${CMAKE_CURRENT_BINARY_DIR}/terrain_skinned_vert_spv.h")
add_custom_command(OUTPUT "${skinned_header}"
    COMMAND "${NATIVE_SCENE_GLSLANG}" --target-env vulkan1.0 -DNATIVE_SCENE_STANDALONE_DRUM=1 -DNATIVE_SCENE_SKINNING=1
            --vn terrain_skinned_vert_spv -o "${skinned_header}" "${skinned_source}"
    DEPENDS "${skinned_source}" "${CMAKE_CURRENT_SOURCE_DIR}/drum.glsl"
    VERBATIM)
list(APPEND shader_headers "${skinned_header}")

foreach(shader IN ITEMS shadow_apply.vert shadow_apply.frag shadow_mask.frag
                        shadow_rigid.vert shadow_rigid_mask.vert shadow_skin.vert shadow_skin_mask.vert)
    string(REPLACE "." "_" name "${shader}")
    set(header "${CMAKE_CURRENT_BINARY_DIR}/${name}_spv.h")
    set(source "${CMAKE_CURRENT_SOURCE_DIR}/${shader}")
    set(defines)
    set(deps)
    if(shader MATCHES "^shadow_(rigid|skin)")
        set(source "${skinned_source}")
        set(defines -DNATIVE_SCENE_STANDALONE_DRUM=1 -DNATIVE_SCENE_SHADOW=1)
        set(deps "${CMAKE_CURRENT_SOURCE_DIR}/drum.glsl")
        if(shader MATCHES "^shadow_skin")
            list(APPEND defines -DNATIVE_SCENE_SKINNING=1)
        endif()
        if(shader MATCHES "_mask")
            list(APPEND defines -DNATIVE_SCENE_MASK_ALPHA=1)
        endif()
    elseif(shader STREQUAL "shadow_apply.frag")
        set(deps "${CMAKE_CURRENT_SOURCE_DIR}/directional_shadow.glsl")
    endif()
    add_custom_command(OUTPUT "${header}"
        COMMAND "${NATIVE_SCENE_GLSLANG}" --target-env vulkan1.0 ${defines}
                --vn "${name}_spv" -o "${header}" "${source}"
        DEPENDS "${source}" ${deps}
        VERBATIM)
    list(APPEND shader_headers "${header}")
endforeach()

set(foliage_vert "${CMAKE_CURRENT_BINARY_DIR}/terrain_foliage_vert_spv.h")
set(skinned_foliage_vert "${CMAKE_CURRENT_BINARY_DIR}/terrain_skinned_foliage_vert_spv.h")
set(foliage_frag "${CMAKE_CURRENT_BINARY_DIR}/terrain_foliage_frag_spv.h")
add_custom_command(OUTPUT "${foliage_vert}"
    COMMAND "${NATIVE_SCENE_GLSLANG}" --target-env vulkan1.0 -DNATIVE_SCENE_STANDALONE_DRUM=1 -DNATIVE_SCENE_FOLIAGE=1
            --vn terrain_foliage_vert_spv -o "${foliage_vert}" "${skinned_source}"
    DEPENDS "${skinned_source}" "${CMAKE_CURRENT_SOURCE_DIR}/drum.glsl"
    VERBATIM)
add_custom_command(OUTPUT "${skinned_foliage_vert}"
    COMMAND "${NATIVE_SCENE_GLSLANG}" --target-env vulkan1.0 -DNATIVE_SCENE_STANDALONE_DRUM=1 -DNATIVE_SCENE_FOLIAGE=1
            -DNATIVE_SCENE_SKINNING=1 -DNATIVE_SCENE_PALETTE_SET=3
            --vn terrain_skinned_foliage_vert_spv -o "${skinned_foliage_vert}" "${skinned_source}"
    DEPENDS "${skinned_source}" "${CMAKE_CURRENT_SOURCE_DIR}/drum.glsl"
    VERBATIM)
add_custom_command(OUTPUT "${foliage_frag}"
    COMMAND "${NATIVE_SCENE_GLSLANG}" --target-env vulkan1.0 --vn terrain_foliage_frag_spv
            -o "${foliage_frag}" "${CMAKE_CURRENT_SOURCE_DIR}/terrain_foliage.frag"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/terrain_foliage.frag" ${lighting_deps}
    VERBATIM)
list(APPEND shader_headers "${foliage_vert}" "${skinned_foliage_vert}" "${foliage_frag}")

foreach(variant IN ITEMS textured foliage shadow shadow_mask)
    set(header "${CMAKE_CURRENT_BINARY_DIR}/plant_wind_${variant}_vert_spv.h")
    set(defines -DNATIVE_SCENE_STANDALONE_DRUM=1 -DNATIVE_SCENE_PLANT_WIND=1)
    if(variant STREQUAL "foliage")
        list(APPEND defines -DNATIVE_SCENE_FOLIAGE=1)
    elseif(variant STREQUAL "shadow" OR variant STREQUAL "shadow_mask")
        list(APPEND defines -DNATIVE_SCENE_SHADOW=1)
        if(variant STREQUAL "shadow_mask")
            list(APPEND defines -DNATIVE_SCENE_MASK_ALPHA=1)
        endif()
    endif()
    add_custom_command(OUTPUT "${header}"
        COMMAND "${NATIVE_SCENE_GLSLANG}" --target-env vulkan1.0 ${defines}
                --vn "plant_wind_${variant}_vert_spv" -o "${header}" "${skinned_source}"
        DEPENDS "${skinned_source}" "${CMAKE_CURRENT_SOURCE_DIR}/drum.glsl"
                "${CMAKE_CURRENT_SOURCE_DIR}/plant_wind.glsl"
        VERBATIM)
    list(APPEND shader_headers "${header}")
endforeach()

set(grass_detail "${CMAKE_CURRENT_BINARY_DIR}/terrain_grass_detail_frag_spv.h")
add_custom_command(OUTPUT "${grass_detail}"
    COMMAND "${NATIVE_SCENE_GLSLANG}" --target-env vulkan1.0 -DNATIVE_GRASS_NORMAL=1
            --vn terrain_grass_detail_frag_spv -o "${grass_detail}" "${CMAKE_CURRENT_SOURCE_DIR}/terrain_grass.frag"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/terrain_grass.frag"
            "${CMAKE_CURRENT_SOURCE_DIR}/terrain_material/grass_frame.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/terrain_material/grass_lookup.glsl"
            ${lighting_deps}
    VERBATIM)
list(APPEND shader_headers "${grass_detail}")

set(material_shadow_grass_includes outdoor_lighting.glsl display_color.glsl directional_shadow.glsl
    terrain_material/grass_frame.glsl terrain_material/grass_lookup.glsl)
compile_native_scene_shader(terrain_grass.frag material_shadow_grass_frag
    DEFINES NATIVE_SCENE_MATERIAL_SHADOWS=1 INCLUDES ${material_shadow_grass_includes})
compile_native_scene_shader(terrain_grass.frag material_shadow_grass_detail_frag
    DEFINES NATIVE_SCENE_MATERIAL_SHADOWS=1 NATIVE_GRASS_NORMAL=1 INCLUDES ${material_shadow_grass_includes})
compile_native_scene_shader(terrain_grass.frag material_shadow_grass_edge_frag
    DEFINES NATIVE_SCENE_MATERIAL_SHADOWS=1 NATIVE_GRASS_NORMAL=1 NATIVE_GRASS_EDGE=1 INCLUDES ${material_shadow_grass_includes})
compile_native_scene_shader(terrain_grass.vert material_shadow_grass_vert
    DEFINES NATIVE_SCENE_MATERIAL_SHADOWS=1 NATIVE_SCENE_STANDALONE_DRUM=1
    INCLUDES drum.glsl terrain_material/grass_frame.glsl terrain_material/terrain_transform.glsl)
compile_native_scene_shader(terrain_grass.vert material_shadow_grass_edge_vert
    DEFINES NATIVE_SCENE_MATERIAL_SHADOWS=1 NATIVE_SCENE_STANDALONE_DRUM=1 NATIVE_GRASS_NORMAL=1 NATIVE_GRASS_EDGE=1
    INCLUDES drum.glsl terrain_material/grass_frame.glsl terrain_material/terrain_transform.glsl)

foreach(stage IN ITEMS vert frag)
    set(grass_edge "${CMAKE_CURRENT_BINARY_DIR}/terrain_grass_edge_${stage}_spv.h")
    add_custom_command(OUTPUT "${grass_edge}"
        COMMAND "${NATIVE_SCENE_GLSLANG}" --target-env vulkan1.0 -DNATIVE_GRASS_NORMAL=1 -DNATIVE_GRASS_EDGE=1
                -DNATIVE_SCENE_STANDALONE_DRUM=1 --vn "terrain_grass_edge_${stage}_spv" -o "${grass_edge}"
                "${CMAKE_CURRENT_SOURCE_DIR}/terrain_grass.${stage}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/terrain_grass.${stage}" "${CMAKE_CURRENT_SOURCE_DIR}/drum.glsl"
                "${CMAKE_CURRENT_SOURCE_DIR}/terrain_material/grass_frame.glsl"
                "${CMAKE_CURRENT_SOURCE_DIR}/terrain_material/grass_lookup.glsl"
                ${lighting_deps}
        VERBATIM)
    list(APPEND shader_headers "${grass_edge}")
endforeach()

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

foreach(variant IN ITEMS vert skinned_vert tint_vert skinned_tint_vert vertex_tint_vert skinned_vertex_tint_vert frag)
    set(stage vert)
    set(defines -DNATIVE_SCENE_STANDALONE_DRUM=1)
    if(variant MATCHES "tint")
        list(APPEND defines -DNATIVE_SCENE_PARK_TINT=1)
    endif()
    if(variant MATCHES "vertex_tint")
        list(APPEND defines -DNATIVE_SCENE_PARK_VERTEX_TINT=1)
    endif()
    if(variant MATCHES "skinned")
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

compile_native_scene_shader(park_surface.frag park_surface_wearable_frag
    DEFINES NATIVE_SCENE_PARK_WEARABLE=1
    INCLUDES display_color.glsl scene_tone.glsl park_atmosphere.glsl park_surface_probe.glsl park_surface_brdf.glsl
             park_wearable_edge.glsl)
compile_native_scene_shader(park_surface.frag park_surface_emissive_frag
    DEFINES NATIVE_SCENE_PARK_EMISSIVE=1
    INCLUDES display_color.glsl scene_tone.glsl park_atmosphere.glsl park_surface_probe.glsl park_surface_brdf.glsl
             park_wearable_edge.glsl)
compile_native_scene_shader(park_surface.frag park_surface_indexed_emissive_frag
    DEFINES NATIVE_SCENE_PARK_EMISSIVE=1 NATIVE_SCENE_PARK_INDEXED_EMISSION=1
    INCLUDES display_color.glsl scene_tone.glsl park_atmosphere.glsl park_surface_probe.glsl park_surface_brdf.glsl
             park_wearable_edge.glsl)
compile_native_scene_shader(park_surface.frag park_surface_tint_frag
    DEFINES NATIVE_SCENE_PARK_TINT=1
    INCLUDES display_color.glsl scene_tone.glsl park_atmosphere.glsl park_surface_probe.glsl park_surface_brdf.glsl
             park_wearable_edge.glsl)
compile_native_scene_shader(park_surface.frag park_surface_vertex_tint_frag
    DEFINES NATIVE_SCENE_PARK_TINT=1 NATIVE_SCENE_PARK_VERTEX_TINT=1
    INCLUDES display_color.glsl scene_tone.glsl park_atmosphere.glsl park_surface_probe.glsl park_surface_brdf.glsl
             park_wearable_edge.glsl)
compile_native_scene_shader(park_surface.frag park_surface_masked_wearable_frag
    DEFINES NATIVE_SCENE_PARK_WEARABLE=1 NATIVE_SCENE_PARK_MASKED_WEARABLE=1
    INCLUDES display_color.glsl scene_tone.glsl park_atmosphere.glsl park_surface_probe.glsl park_surface_brdf.glsl
             park_wearable_edge.glsl)

set(material_shadow_park_includes display_color.glsl scene_tone.glsl park_atmosphere.glsl park_surface_probe.glsl
    park_surface_brdf.glsl park_wearable_edge.glsl directional_shadow.glsl)
compile_native_scene_shader(park_surface.frag park_surface_masked_hair_frag
    DEFINES NATIVE_SCENE_PARK_WEARABLE=1 NATIVE_SCENE_PARK_MASKED_HAIR=1
    INCLUDES display_color.glsl scene_tone.glsl park_atmosphere.glsl park_surface_probe.glsl park_surface_brdf.glsl
             park_wearable_edge.glsl)
compile_native_scene_shader(park_surface.frag material_shadow_park_frag
    DEFINES NATIVE_SCENE_MATERIAL_SHADOWS=1 INCLUDES ${material_shadow_park_includes})
compile_native_scene_shader(park_surface.frag material_shadow_park_emissive_frag
    DEFINES NATIVE_SCENE_MATERIAL_SHADOWS=1 NATIVE_SCENE_PARK_EMISSIVE=1 INCLUDES ${material_shadow_park_includes})
compile_native_scene_shader(park_surface.frag material_shadow_park_indexed_emissive_frag
    DEFINES NATIVE_SCENE_MATERIAL_SHADOWS=1 NATIVE_SCENE_PARK_EMISSIVE=1 NATIVE_SCENE_PARK_INDEXED_EMISSION=1
    INCLUDES ${material_shadow_park_includes})
compile_native_scene_shader(park_surface.frag material_shadow_park_tint_frag
    DEFINES NATIVE_SCENE_MATERIAL_SHADOWS=1 NATIVE_SCENE_PARK_TINT=1 INCLUDES ${material_shadow_park_includes})
compile_native_scene_shader(park_surface.frag material_shadow_park_vertex_tint_frag
    DEFINES NATIVE_SCENE_MATERIAL_SHADOWS=1 NATIVE_SCENE_PARK_TINT=1 NATIVE_SCENE_PARK_VERTEX_TINT=1
    INCLUDES ${material_shadow_park_includes})
compile_native_scene_shader(park_surface.frag material_shadow_park_wearable_frag
    DEFINES NATIVE_SCENE_MATERIAL_SHADOWS=1 NATIVE_SCENE_PARK_WEARABLE=1 INCLUDES ${material_shadow_park_includes})
compile_native_scene_shader(park_surface.frag material_shadow_park_masked_hair_frag
    DEFINES NATIVE_SCENE_MATERIAL_SHADOWS=1 NATIVE_SCENE_PARK_WEARABLE=1 NATIVE_SCENE_PARK_MASKED_HAIR=1
    INCLUDES ${material_shadow_park_includes})
compile_native_scene_shader(park_surface.frag material_shadow_park_masked_wearable_frag
    DEFINES NATIVE_SCENE_MATERIAL_SHADOWS=1 NATIVE_SCENE_PARK_WEARABLE=1 NATIVE_SCENE_PARK_MASKED_WEARABLE=1
    INCLUDES ${material_shadow_park_includes})

foreach(stage vert frag)
    set(source "${CMAKE_CURRENT_SOURCE_DIR}/sky_capture/room_probe_proxy.${stage}")
    set(header "${CMAKE_CURRENT_BINARY_DIR}/room_probe_proxy_${stage}_spv.h")
    add_custom_command(OUTPUT "${header}"
        COMMAND "${NATIVE_SCENE_GLSLANG}" --target-env vulkan1.0 --vn "room_probe_proxy_${stage}_spv"
                -o "${header}" "${source}"
        DEPENDS "${source}" VERBATIM)
    list(APPEND shader_headers "${header}")
endforeach()

compile_native_scene_shader(sky_capture/room_probe_finish.vert room_probe_finish_vert
    INCLUDES sky_capture/room_probe_finish_material.glsl)
compile_native_scene_shader(sky_capture/room_probe_finish.frag room_probe_finish_wall_frag
    INCLUDES sky_capture/room_probe_finish_material.glsl park_surface_probe.glsl park_surface_brdf.glsl)
compile_native_scene_shader(sky_capture/room_probe_finish.frag room_probe_finish_floor_frag
    DEFINES NATIVE_HOME_CUBE_FLOOR=1
    INCLUDES sky_capture/room_probe_finish_material.glsl park_surface_probe.glsl park_surface_brdf.glsl)

compile_native_scene_shader(sky_capture/home_room_probe_shell.vert home_room_probe_shell_vert
    INCLUDES sky_capture/room_probe_finish_material.glsl)
compile_native_scene_shader(sky_capture/home_room_probe_shell.frag home_room_probe_shell_frag
    INCLUDES sky_capture/room_probe_finish_material.glsl park_surface_probe.glsl park_surface_brdf.glsl)

compile_native_scene_shader(sky_capture/room_probe_opaque.vert room_probe_opaque_vert)
compile_native_scene_shader(sky_capture/room_probe_opaque.frag room_probe_opaque_frag)
compile_native_scene_shader(sky_capture/room_probe_wall_foliage.vert room_probe_wall_vert DEFINES ROOM_PROBE_WALL=1)
compile_native_scene_shader(sky_capture/room_probe_wall.frag room_probe_wall_frag)
compile_native_scene_shader(sky_capture/room_probe_wall_foliage.vert room_probe_foliage_vert)
compile_native_scene_shader(sky_capture/room_probe_foliage.frag room_probe_foliage_frag)
compile_native_scene_shader(sky_capture/room_probe_wood_fence.vert room_probe_wood_fence_vert)
compile_native_scene_shader(sky_capture/room_probe_wood_fence.frag room_probe_wood_fence_frag)
compile_native_scene_shader(sky_capture/room_probe_window.vert room_probe_window_vert)
compile_native_scene_shader(sky_capture/room_probe_window.frag room_probe_window_frag)
compile_native_scene_shader(sky_capture/room_probe_grass.vert room_probe_grass_vert
    DEFINES NATIVE_GRASS_ROOM_ATLAS=1 INCLUDES sky_capture/room_probe_grass_material.glsl)
compile_native_scene_shader(sky_capture/room_probe_grass.frag room_probe_grass_frag
    DEFINES NATIVE_GRASS_PROBE_WRITER=1 NATIVE_GRASS_ROOM_ATLAS=1
    INCLUDES sky_capture/room_probe_grass_material.glsl display_color.glsl park_surface_probe.glsl park_surface_brdf.glsl)
compile_native_scene_shader(sky_capture/room_probe_soil_road.vert room_probe_soil_road_vert
    INCLUDES sky_capture/room_probe_soil_road.glsl sky_capture/room_probe_grass_material.glsl)
compile_native_scene_shader(sky_capture/room_probe_soil_road.frag room_probe_soil_road_frag
    INCLUDES sky_capture/room_probe_soil_road.glsl sky_capture/room_probe_grass_material.glsl)
compile_native_scene_shader(sky_capture/room_probe_cliff_fringe.vert room_probe_cliff_fringe_vert)
compile_native_scene_shader(sky_capture/room_probe_cliff_fringe.frag room_probe_cliff_fringe_frag
    INCLUDES sky_capture/room_probe_cliff_fringe.glsl sky_capture/room_probe_grass_material.glsl)
compile_native_scene_shader(sky_capture/room_probe_proc_grass.vert room_probe_proc_grass_vert
    INCLUDES sky_capture/room_probe_proc_grass.glsl terrain_material/procedural_grass.glsl)
compile_native_scene_shader(terrain_material/field_grass.vert field_grass_vert
    INCLUDES drum.glsl terrain_material/field_grass_deformation.glsl terrain_material/procedural_grass.glsl)
compile_native_scene_shader(terrain_material/field_grass.vert field_grass_shadow_vert
    DEFINES NATIVE_SCENE_SHADOW=1
    INCLUDES drum.glsl terrain_material/field_grass_deformation.glsl terrain_material/procedural_grass.glsl)
foreach(variant IN ITEMS material material_edge receiver receiver_edge)
    set(defines NATIVE_SCENE_FIELD_GRASS=1)
    if(variant MATCHES "edge$")
        list(APPEND defines NATIVE_GRASS_EDGE=1)
    endif()
    if(variant MATCHES "^receiver")
        list(APPEND defines NATIVE_SCENE_MATERIAL_SHADOWS=1)
    endif()
    compile_native_scene_shader(terrain_grass.vert field_grass_${variant}_vert DEFINES ${defines}
        INCLUDES drum.glsl terrain_material/grass_frame.glsl terrain_material/grass_lookup.glsl
            terrain_material/field_grass_deformation.glsl terrain_material/procedural_grass.glsl)
endforeach()
compile_native_scene_shader(sky_capture/room_probe_proc_grass.frag room_probe_proc_grass_frag
    INCLUDES sky_capture/room_probe_proc_grass.glsl park_surface_probe.glsl)
compile_native_scene_shader(sky_capture/room_probe_grass_xlu.vert room_probe_grass_xlu_vert
    INCLUDES sky_capture/room_probe_grass_xlu.glsl sky_capture/room_probe_grass_material.glsl)
compile_native_scene_shader(sky_capture/room_probe_grass_xlu.frag room_probe_grass_xlu_frag
    INCLUDES sky_capture/room_probe_grass_xlu.glsl sky_capture/room_probe_grass_material.glsl)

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

    add_executable(native_scene_viewer window_main.cpp snapshot.cpp viewer_album_capture.cpp)
    target_include_directories(native_scene_viewer PRIVATE "${NATIVE_SCENE_VULKAN_INCLUDE}" "${CMAKE_CURRENT_SOURCE_DIR}/live_probe")
    target_link_libraries(native_scene_viewer PRIVATE native_scene_vulkan native_scene_game_asset user32 gdi32 bcrypt ole32 windowscodecs)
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
        if(WIN32)
            target_link_libraries(native_scene_game_material_test PRIVATE gdi32)
        endif()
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
    add_executable(native_scene_room_probe_source_test sky_capture/test_room_probe_illuminance_source.cpp)
    target_compile_features(native_scene_room_probe_source_test PRIVATE cxx_std_20)
    target_link_libraries(native_scene_room_probe_source_test PRIVATE Threads::Threads)
    add_test(NAME native_scene_room_probe_source COMMAND native_scene_room_probe_source_test)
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
    target_include_directories(native_scene_backend_test PRIVATE "${NATIVE_SCENE_VULKAN_INCLUDE}")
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
