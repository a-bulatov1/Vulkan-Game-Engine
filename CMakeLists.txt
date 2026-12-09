# rm -rf build/
# cmake --preset debug_windows
# cmake --build --preset debug_windows --target run

cmake_minimum_required(VERSION 3.29)

project(VBGE)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

find_package(glfw3 REQUIRED)
find_package(glm REQUIRED)
find_package(Vulkan 1.4.335 REQUIRED)

find_program(SLANGC_EXECUTABLE slangc HINTS $ENV{VULKAN_SDK}/bin REQUIRED)

# --- Model export (Blender -> glb), runs at configure time ---
option(EXPORT_MODELS "Export .blend files to .glb during configure" ON)

if(EXPORT_MODELS)
    # reconfigure (and so re-export) when a .blend is added, removed, or edited
    file(GLOB BLEND_FILES CONFIGURE_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/assets/blend/*.blend)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${BLEND_FILES})

    execute_process(COMMAND python autoexportmodels.py
        WORKING_DIRECTORY ${CMAKE_CURRENT_LIST_DIR}
        RESULT_VARIABLE EXPORT_RESULT)
    if(NOT EXPORT_RESULT EQUAL 0)
        message(FATAL_ERROR "Model export failed (${EXPORT_RESULT})")
    endif()
endif()

# --- Executable ---
file(GLOB_RECURSE SOURCE_FILES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp)
list(FILTER SOURCE_FILES EXCLUDE REGEX "/src/libraries/")   # never build vendored code

add_executable(engine ${SOURCE_FILES})
set_target_properties(engine PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/engine
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON)

# your own headers: normal include dirs, so warnings in them still show
target_include_directories(engine PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ECS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/systems)

# third-party single-header libraries: SYSTEM silences their warnings
target_include_directories(engine SYSTEM PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/libraries)

target_link_libraries(engine PRIVATE Vulkan::Vulkan glfw glm::glm)
target_compile_definitions(engine PRIVATE
    GLM_FORCE_DEPTH_ZERO_TO_ONE
    GLM_FORCE_DEFAULT_ALIGNED_GENTYPES
    GLM_ENABLE_EXPERIMENTAL
    VULKAN_HPP_DISPATCH_LOADER_DYNAMIC=1
    VULKAN_HPP_NO_STRUCT_CONSTRUCTORS=1
    VULKAN_HPP_HANDLE_ERROR_OUT_OF_DATE_AS_SUCCESS
)

# --- Shaders (Slang) ---
set(SHADERS_DIR ${CMAKE_BINARY_DIR}/engine/shaders)
file(GLOB SLANG_SHADER_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/shaders/*.slang)
message(STATUS "Slang sources: ${SLANG_SHADER_SOURCES}")

if(SLANG_SHADER_SOURCES)
    add_custom_command(
        OUTPUT ${SHADERS_DIR}/slang.spv
        COMMAND ${CMAKE_COMMAND} -E make_directory ${SHADERS_DIR}
        COMMAND ${SLANGC_EXECUTABLE} ${SLANG_SHADER_SOURCES} -target spirv -profile spirv_1_4+spvRayQueryKHR
                -emit-spirv-directly -fvk-use-entrypoint-name -entry vertMain -entry fragMain
                -o ${SHADERS_DIR}/slang.spv
        WORKING_DIRECTORY ${SHADERS_DIR}
        DEPENDS ${SLANG_SHADER_SOURCES}
        COMMENT "Compiling Slang shaders"
        VERBATIM
    )
    add_custom_target(engine_shaders DEPENDS ${SHADERS_DIR}/slang.spv)
    add_dependencies(engine engine_shaders)
endif()

# --- Assets (copied at configure time, after the export above) ---
file(GLOB MODEL_FILES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/assets/models/*.obj
    ${CMAKE_CURRENT_SOURCE_DIR}/assets/models/*.glb)
if(MODEL_FILES)
    file(COPY ${MODEL_FILES} DESTINATION ${CMAKE_BINARY_DIR}/engine/assets/models)
endif()

file(GLOB TEXTURE_FILES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/assets/textures/*.png
    ${CMAKE_CURRENT_SOURCE_DIR}/assets/textures/*.jpg)
if(TEXTURE_FILES)
    file(COPY ${TEXTURE_FILES} DESTINATION ${CMAKE_BINARY_DIR}/engine/assets/textures)
endif()

add_custom_target(run
    COMMAND engine
    DEPENDS engine
    WORKING_DIRECTORY ${CMAKE_BINARY_DIR}/engine
    USES_TERMINAL
)