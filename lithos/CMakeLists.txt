cmake_minimum_required(VERSION 3.24)
project(lithos LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(LITHOS_FETCH_SDL3 "Download and build SDL3 from source if not installed on the system" OFF)
option(LITHOS_ENABLE_ASAN "Enable AddressSanitizer and UndefinedBehaviorSanitizer in Debug builds" OFF)
option(LITHOS_ANDROID_LITE "Build lean CPU-only touch edition for Android" OFF)
option(LITHOS_BUILD_TESTS "Build standalone headless geodesic verification tests" OFF)

if(ANDROID OR LITHOS_ANDROID_LITE)
    set(_DEFAULT_ENABLE_VULKAN OFF)
else()
    set(_DEFAULT_ENABLE_VULKAN ON)
endif()
option(LITHOS_ENABLE_VULKAN "Compile Vulkan SDL3 GPU compute backend and SPIR-V shaders" ${_DEFAULT_ENABLE_VULKAN})

if(MINGW)
    option(LITHOS_MINGW_STATIC_RUNTIME "Statically link libstdc++/libgcc/winpthread on MinGW-w64" ON)
endif()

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
        if(ANDROID)
            set(SDL_SHARED ON CACHE BOOL "" FORCE)
            set(SDL_STATIC OFF CACHE BOOL "" FORCE)
        else()
            set(SDL_SHARED OFF CACHE BOOL "" FORCE)
            set(SDL_STATIC ON CACHE BOOL "" FORCE)
        endif()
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
            "Install SDL3 on your system, or re-run CMake with:\n"
            "  cmake -B build -DLITHOS_FETCH_SDL3=ON\n"
        )
    endif()
endif()

# ------------------------------------------------------------------------------
# SPIR-V Shader Compilation (only when Vulkan backend is enabled)
# ------------------------------------------------------------------------------
set(SHADER_OUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/shaders")
set(COMPILED_SHADERS "")

if(LITHOS_ENABLE_VULKAN)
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
            "Install shaderc/glslc (or disable Vulkan with -DLITHOS_ENABLE_VULKAN=OFF).\n"
        )
    endif()

    set(SHADER_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/shaders")
    file(MAKE_DIRECTORY "${SHADER_OUT_DIR}")

    set(SHADER_SOURCES
        genesis.comp
        brush.comp
        tectonics.comp
        plate_heal.comp
        isostasy_volcanism.comp
        province_rift.comp
        weather_climate.comp
        ocean_currents.comp
        erosion_hydro.comp
        hydro_river.comp
        bio_hazard.comp
        biome_relief.comp
        vitals_reduce.comp
        slice_sample.comp
        world.vert
        world.frag
        slice.vert
        slice.frag
        hud.vert
        hud.frag
    )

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
endif()

# ------------------------------------------------------------------------------
# Sources
# ------------------------------------------------------------------------------
set(LITHOS_SOURCES
    src/main.cpp
    src/core/Config.cpp
    src/core/Snapshot.cpp
    src/core/WorldBlueprint.cpp
    src/core/EarthPresets.cpp
    src/core/GeodesicMesh.cpp
    src/core/GeodesicSim.cpp
    src/core/BackendFactory.cpp
    src/cpu/CpuBackend.cpp
    src/ui/Hud.cpp
    src/ui/BlueprintEditor.cpp
)

if(NOT LITHOS_ANDROID_LITE)
    list(APPEND LITHOS_SOURCES
        src/gpu/GlLoader.cpp
        src/gpu/GlBackend.cpp
    )
endif()

if(LITHOS_ENABLE_VULKAN)
    list(APPEND LITHOS_SOURCES
        src/gpu/GpuContext.cpp
        src/gpu/Simulation.cpp
        src/gpu/Renderer.cpp
        src/gpu/VulkanBackend.cpp
    )
endif()

# ------------------------------------------------------------------------------
# Target (SHARED libmain.so on Android, WIN32/console executable on desktop)
# ------------------------------------------------------------------------------
if(ANDROID)
    add_library(main SHARED ${LITHOS_SOURCES})
    set(LITHOS_TARGET main)
else()
    add_executable(lithos ${LITHOS_SOURCES})
    set(LITHOS_TARGET lithos)
endif()

if(LITHOS_ENABLE_VULKAN)
    add_dependencies(${LITHOS_TARGET} lithos_shaders)
endif()

target_include_directories(${LITHOS_TARGET} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")

if(TARGET SDL3::SDL3)
    target_link_libraries(${LITHOS_TARGET} PRIVATE SDL3::SDL3)
elseif(TARGET SDL3::SDL3-static)
    target_link_libraries(${LITHOS_TARGET} PRIVATE SDL3::SDL3-static)
endif()

if(ANDROID)
    target_link_libraries(${LITHOS_TARGET} PRIVATE android log)
elseif(UNIX AND NOT APPLE)
    target_link_libraries(${LITHOS_TARGET} PRIVATE m dl pthread)
elseif(WIN32)
    if(MINGW AND LITHOS_MINGW_STATIC_RUNTIME)
        target_link_options(${LITHOS_TARGET} PRIVATE -static-libgcc -static-libstdc++)
    endif()
    # Copy runtime shaders (and SDL3.dll when built shared) next to lithos.exe
    if(LITHOS_ENABLE_VULKAN)
        add_custom_command(TARGET ${LITHOS_TARGET} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_directory "${SHADER_OUT_DIR}" "$<TARGET_FILE_DIR:${LITHOS_TARGET}>/shaders"
            COMMENT "Copying SPIR-V shaders beside lithos.exe"
        )
    endif()
    if(TARGET SDL3::SDL3)
        add_custom_command(TARGET ${LITHOS_TARGET} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:SDL3::SDL3>" "$<TARGET_FILE_DIR:${LITHOS_TARGET}>"
            COMMENT "Copying SDL3.dll beside lithos.exe"
        )
    endif()
endif()

target_compile_definitions(${LITHOS_TARGET} PRIVATE
    LITHOS_SHADER_DIR="shaders"
)
if(LITHOS_ANDROID_LITE)
    target_compile_definitions(${LITHOS_TARGET} PRIVATE LITHOS_ANDROID_LITE=1)
endif()
if(NOT LITHOS_ENABLE_VULKAN)
    target_compile_definitions(${LITHOS_TARGET} PRIVATE LITHOS_DISABLE_VULKAN=1)
endif()

if(MSVC)
    target_compile_options(${LITHOS_TARGET} PRIVATE
        /W4 /EHsc /permissive-
        $<$<CONFIG:Release>:/O2 /DNDEBUG>
        $<$<CONFIG:Debug>:/Od /Zi>
    )
else()
    target_compile_options(${LITHOS_TARGET} PRIVATE
        -Wall -Wextra -Wpedantic
        $<$<CONFIG:Release>:-O3>
        $<$<CONFIG:Debug>:-O0 -g>
    )
endif()

if(LITHOS_ENABLE_ASAN AND NOT MSVC)
    target_compile_options(${LITHOS_TARGET} PRIVATE $<$<CONFIG:Debug>:-fsanitize=address,undefined -fno-omit-frame-pointer>)
    target_link_options(${LITHOS_TARGET} PRIVATE $<$<CONFIG:Debug>:-fsanitize=address,undefined>)
endif()

# Install rules for clean desktop deployment
if(NOT ANDROID)
    install(TARGETS ${LITHOS_TARGET} RUNTIME DESTINATION bin)
    if(LITHOS_ENABLE_VULKAN)
        install(DIRECTORY "${SHADER_OUT_DIR}/" DESTINATION bin/shaders)
    endif()
endif()

if(LITHOS_BUILD_TESTS AND NOT ANDROID)
    enable_testing()
    add_executable(geodesic_verify
        tests/geodesic_verify.cpp
        src/core/GeodesicMesh.cpp
        src/core/GeodesicSim.cpp
    )
    target_include_directories(geodesic_verify PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(geodesic_verify PRIVATE m)
    if(NOT MSVC)
        target_compile_options(geodesic_verify PRIVATE -Wall -Wextra -Wpedantic -O2)
    endif()
    add_test(NAME geodesic_verify COMMAND geodesic_verify)
endif()
