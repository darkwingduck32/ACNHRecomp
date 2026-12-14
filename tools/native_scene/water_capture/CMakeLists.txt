cmake_minimum_required(VERSION 3.20)
project(native_wave_field LANGUAGES CXX)

set(private_path "${CMAKE_CURRENT_SOURCE_DIR}/../../../private")
find_path(vulkan_include vulkan/vulkan.h REQUIRED HINTS
    "$ENV{VULKAN_SDK}/Include" "${private_path}/third_party/Vulkan-Headers-1.4.357/include")
find_library(vulkan_loader NAMES vulkan-1 vulkan HINTS "$ENV{VULKAN_SDK}/Lib")
find_program(glslang NAMES glslang glslangValidator REQUIRED HINTS
    "$ENV{VULKAN_SDK}/Bin" "${private_path}/third_party/glslang-16.6.0/bin")

set(shader "${CMAKE_CURRENT_SOURCE_DIR}/wave_field.comp")
set(generated "${CMAKE_CURRENT_BINARY_DIR}/wave_field_spv.h")
add_custom_command(OUTPUT "${generated}"
    COMMAND "${glslang}" --target-env vulkan1.0 --vn wave_field_spv -o "${generated}" "${shader}"
    DEPENDS "${shader}" "${CMAKE_CURRENT_SOURCE_DIR}/wave_math.glsl" VERBATIM)
add_executable(native_wave_field wave_vulkan.cpp "${generated}")
target_compile_features(native_wave_field PRIVATE cxx_std_20)
target_include_directories(native_wave_field PRIVATE "${vulkan_include}" "${CMAKE_CURRENT_BINARY_DIR}")

if(vulkan_loader)
    target_link_libraries(native_wave_field PRIVATE "${vulkan_loader}")
elseif(MSVC)
    set(import_library "${CMAKE_CURRENT_BINARY_DIR}/native_vulkan.lib")
    set(exports "${CMAKE_CURRENT_SOURCE_DIR}/../vulkan-1.def")
    add_custom_command(OUTPUT "${import_library}"
        COMMAND "${CMAKE_AR}" /NOLOGO "/DEF:${exports}"
                "/MACHINE:${CMAKE_CXX_COMPILER_ARCHITECTURE_ID}" "/OUT:${import_library}"
        DEPENDS "${exports}" VERBATIM)
    add_custom_target(wave_vulkan_import DEPENDS "${import_library}")
    add_dependencies(native_wave_field wave_vulkan_import)
    target_link_libraries(native_wave_field PRIVATE "${import_library}")
else()
    message(FATAL_ERROR "Vulkan loader library not found")
endif()
