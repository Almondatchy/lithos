cmake_minimum_required(VERSION 3.24)
project(lithos LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(LITHOS_FETCH_SDL3 "Download and build SDL3 from source if not installed on the system" OFF)
option(LITHOS_ENABLE_ASAN "Enable AddressSanitizer and UndefinedBehaviorSanitizer in Debug builds" OFF)

# ------------------------------------------------------------------------------
# SDL3 Discovery (prefers system package, optional FetchContent fallback)
# ------------------------------------------------------------------------------
if(NOT LITHOS_FETCH_SDL3)
    find_package(SDL3 CONFIG QUIET)
endif()

if(NOT SDL3_FOUND)
    if(LITHOS_FETCH_SDL3)
        include(FetchContent)
        message(STATUS "Fetching SDL3 from GitHub (release-3.2.x)...")
        set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
        set(SDL_TESTS OFF CACHE BOOL "" FORCE)
        set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
        set(SDL_SHARED OFF CACHE BOOL "" FORCE)
        set(SDL_STATIC ON CACHE BOOL "" FORCE)
        FetchContent_Declare(
            SDL3
            GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
            GIT_TAG release-3.2.10
            GIT_SHALLOW TRUE
        )
        FetchContent_MakeAvailable(SDL3)
    else()
        message(FATAL_ERROR
            "SDL3 development package not found.\n"
            "Install SDL3 on your Linux distro (see README.md), or re-run CMake with:\n"
            "  cmake -B build -DLITHOS_FETCH_SDL3=ON\n"
        )
    endif()
endif()

# ------------------------------------------------------------------------------
# SPIR-V Shader Compiler Discovery (glslc or glslangValidator)
# ------------------------------------------------------------------------------
find_program(GLSLC_EXECUTABLE glslc)
find_program(GLSLANG_EXECUTABLE glslangValidator)

if(GLSLC_EXECUTABLE)
    set(SHADER_COMPILER_TYPE "glslc")
    message(STATUS "Using shader compiler: ${GLSLC_EXECUTABLE}")
elseif(GLSLANG_EXECUTABLE)
    set(SHADER_COMPILER_TYPE "glslang")
    message(STATUS "Using shader compiler: ${GLSLANG_EXECUTABLE}")
else()
    message(FATAL_ERROR
        "No GLSL-to-SPIR-V compiler found (need 'glslc' or 'glslangValidator').\n"
        "Install on Linux:\n"
        "  Ubuntu/Debian: sudo apt install glslc   (or glslang-tools)\n"
        "  Fedora:        sudo dnf install glslc   (or glslang)\n"
        "  Arch:          sudo pacman -S shaderc   (or glslang)\n"
    )
endif()

set(SHADER_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/shaders")
set(SHADER_OUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/shaders")
file(MAKE_DIRECTORY "${SHADER_OUT_DIR}")

set(SHADER_SOURCES
    genesis.comp
    brush.comp
    tectonics.comp
    isostasy_volcanism.comp
    weather_climate.comp
    erosion_hydro.comp
    biome_relief.comp
    slice_sample.comp
    world.vert
    world.frag
    slice.vert
    slice.frag
    hud.vert
    hud.frag
)

set(COMPILED_SHADERS "")
foreach(SHADER_FILE IN LISTS SHADER_SOURCES)
    set(INPUT_PATH "${SHADER_SRC_DIR}/${SHADER_FILE}")
    set(OUTPUT_PATH "${SHADER_OUT_DIR}/${SHADER_FILE}.spv")

    if(SHADER_COMPILER_TYPE STREQUAL "glslc")
        add_custom_command(
            OUTPUT "${OUTPUT_PATH}"
            COMMAND "${GLSLC_EXECUTABLE}" --target-env=vulkan1.2 -O "${INPUT_PATH}" -o "${OUTPUT_PATH}"
            DEPENDS "${INPUT_PATH}"
            COMMENT "SPIR-V (glslc): ${SHADER_FILE}"
            VERBATIM
        )
    else()
        add_custom_command(
            OUTPUT "${OUTPUT_PATH}"
            COMMAND "${GLSLANG_EXECUTABLE}" -V --target-env vulkan1.2 -o "${OUTPUT_PATH}" "${INPUT_PATH}"
            DEPENDS "${INPUT_PATH}"
            COMMENT "SPIR-V (glslang): ${SHADER_FILE}"
            VERBATIM
        )
    endif()

    list(APPEND COMPILED_SHADERS "${OUTPUT_PATH}")
endforeach()

add_custom_target(lithos_shaders ALL DEPENDS ${COMPILED_SHADERS})

# ------------------------------------------------------------------------------
# Main Executable
# ------------------------------------------------------------------------------
add_executable(lithos
    src/main.cpp
    src/core/Config.cpp
    src/core/Snapshot.cpp
    src/core/BackendFactory.cpp
    src/gpu/GpuContext.cpp
    src/gpu/Simulation.cpp
    src/gpu/Renderer.cpp
    src/gpu/VulkanBackend.cpp
    src/gpu/GlLoader.cpp
    src/gpu/GlBackend.cpp
    src/cpu/CpuBackend.cpp
    src/ui/Hud.cpp
)

add_dependencies(lithos lithos_shaders)

target_include_directories(lithos PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")

if(TARGET SDL3::SDL3)
    target_link_libraries(lithos PRIVATE SDL3::SDL3)
elseif(TARGET SDL3::SDL3-static)
    target_link_libraries(lithos PRIVATE SDL3::SDL3-static)
endif()

if(UNIX AND NOT APPLE)
    target_link_libraries(lithos PRIVATE m dl pthread)
endif()

target_compile_definitions(lithos PRIVATE
    LITHOS_SHADER_DIR="shaders"
)

target_compile_options(lithos PRIVATE
    -Wall -Wextra -Wpedantic
    $<$<CONFIG:Release>:-O3>
    $<$<CONFIG:Debug>:-O0 -g>
)

if(LITHOS_ENABLE_ASAN)
    target_compile_options(lithos PRIVATE $<$<CONFIG:Debug>:-fsanitize=address,undefined -fno-omit-frame-pointer>)
    target_link_options(lithos PRIVATE $<$<CONFIG:Debug>:-fsanitize=address,undefined>)
endif()

# Install rules for clean Linux deployment
install(TARGETS lithos RUNTIME DESTINATION bin)
install(DIRECTORY "${SHADER_OUT_DIR}/" DESTINATION bin/shaders)
