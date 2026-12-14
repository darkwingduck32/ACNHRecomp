cmake_minimum_required(VERSION 3.20)
project(native_world_ao LANGUAGES CXX)

include(CTest)
if(BUILD_TESTING)
    add_executable(world_ao_source_roster_test source_roster_test.cpp)
    target_compile_features(world_ao_source_roster_test PRIVATE cxx_std_20)
    add_test(NAME world_ao_source_roster COMMAND world_ao_source_roster_test)
    add_executable(world_ao_gaussian_contract_test gaussian_contract_test.cpp)
    target_compile_features(world_ao_gaussian_contract_test PRIVATE cxx_std_20)
    add_test(NAME world_ao_gaussian_contract COMMAND world_ao_gaussian_contract_test)
endif()

set(private_path "${CMAKE_CURRENT_SOURCE_DIR}/../../../private")
find_path(vulkan_include vulkan/vulkan.h REQUIRED HINTS
    "$ENV{VULKAN_SDK}/Include" "${private_path}/third_party/Vulkan-Headers-1.4.357/include")
find_library(vulkan_loader NAMES vulkan-1 vulkan HINTS "$ENV{VULKAN_SDK}/Lib")
find_program(glslang NAMES glslang glslangValidator REQUIRED HINTS
    "$ENV{VULKAN_SDK}/Bin" "${private_path}/third_party/glslang-16.6.0/bin")

foreach(stage IN ITEMS vert frag)
    set(source "${CMAKE_CURRENT_SOURCE_DIR}/world_ao.${stage}")
    set(shader "${CMAKE_CURRENT_BINARY_DIR}/world_ao_${stage}.h")
    add_custom_command(OUTPUT "${shader}"
        COMMAND "${glslang}" --target-env vulkan1.0 --vn "world_ao_${stage}"
                -o "${shader}" "${source}"
        DEPENDS "${source}" "${CMAKE_CURRENT_SOURCE_DIR}/ao_inputs.glsl" VERBATIM)
    list(APPEND shaders "${shader}")
endforeach()

add_executable(native_world_ao vulkan_proof.cpp ${shaders})
target_compile_features(native_world_ao PRIVATE cxx_std_20)
target_include_directories(native_world_ao PRIVATE "${vulkan_include}" "${CMAKE_CURRENT_BINARY_DIR}")
if(vulkan_loader)
    target_link_libraries(native_world_ao PRIVATE "${vulkan_loader}")
elseif(MSVC)
    set(import_library "${CMAKE_CURRENT_BINARY_DIR}/native_vulkan.lib")
    set(exports "${CMAKE_CURRENT_SOURCE_DIR}/../vulkan-1.def")
    add_custom_command(OUTPUT "${import_library}"
        COMMAND "${CMAKE_AR}" /NOLOGO "/DEF:${exports}"
                "/MACHINE:${CMAKE_CXX_COMPILER_ARCHITECTURE_ID}" "/OUT:${import_library}"
        DEPENDS "${exports}" VERBATIM)
    add_custom_target(world_ao_vulkan_import DEPENDS "${import_library}")
    add_dependencies(native_world_ao world_ao_vulkan_import)
    target_link_libraries(native_world_ao PRIVATE "${import_library}")
else()
    message(FATAL_ERROR "Vulkan loader library not found")
endif()
