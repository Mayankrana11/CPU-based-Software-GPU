cmake_minimum_required(VERSION 3.20)

project(SoftwareGPU LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Preserve the direct SDL2 lookup (do not link SDL2main; SDL_MAIN_HANDLED is used).
find_path(SDL2_INCLUDE_DIR
    NAMES SDL.h
    PATHS "C:/msys64/ucrt64/include/SDL2"
    REQUIRED
)

find_library(SDL2_LIBRARY
    NAMES SDL2
    PATHS "C:/msys64/ucrt64/lib"
    REQUIRED
)

# ---------------------------------------------------------------------------
# Core SoftwareGPU static library (platform-independent CPU renderer)
# ---------------------------------------------------------------------------
add_library(SoftwareGPUCore STATIC
    src/math/Math.cpp
    src/renderer/Framebuffer.cpp
    src/renderer/Texture.cpp
    src/renderer/Shader.cpp
    src/renderer/Rasterizer.cpp
    src/gpu/GPU.cpp
    src/gpu/WadLoader.cpp
)

target_include_directories(SoftwareGPUCore PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

if(MSVC)
    target_compile_options(SoftwareGPUCore PRIVATE /W4)
else()
    target_compile_options(SoftwareGPUCore PRIVATE -Wall -Wextra -Wpedantic -O2)
endif()

# ---------------------------------------------------------------------------
# doomgeneric (Chocolate Doom-derived GPL-2.0 engine, no SDL2_mixer required)
# ---------------------------------------------------------------------------
set(DG_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/doomgeneric/doomgeneric")

set(DOOMGENERIC_SOURCES
    "${DG_DIR}/dummy.c"
    "${DG_DIR}/am_map.c"
    "${DG_DIR}/doomdef.c"
    "${DG_DIR}/doomstat.c"
    "${DG_DIR}/dstrings.c"
    "${DG_DIR}/d_event.c"
    "${DG_DIR}/d_items.c"
    "${DG_DIR}/d_iwad.c"
    "${DG_DIR}/d_loop.c"
    "${DG_DIR}/d_main.c"
    "${DG_DIR}/d_mode.c"
    "${DG_DIR}/d_net.c"
    "${DG_DIR}/f_finale.c"
    "${DG_DIR}/f_wipe.c"
    "${DG_DIR}/g_game.c"
    "${DG_DIR}/hu_lib.c"
    "${DG_DIR}/hu_stuff.c"
    "${DG_DIR}/info.c"
    "${DG_DIR}/i_cdmus.c"
    "${DG_DIR}/i_endoom.c"
    "${DG_DIR}/i_joystick.c"
    "${DG_DIR}/i_scale.c"
    "${DG_DIR}/i_sound.c"
    "${DG_DIR}/i_system.c"
    "${DG_DIR}/i_timer.c"
    "${DG_DIR}/memio.c"
    "${DG_DIR}/m_argv.c"
    "${DG_DIR}/m_bbox.c"
    "${DG_DIR}/m_cheat.c"
    "${DG_DIR}/m_config.c"
    "${DG_DIR}/m_controls.c"
    "${DG_DIR}/m_fixed.c"
    "${DG_DIR}/m_menu.c"
    "${DG_DIR}/m_misc.c"
    "${DG_DIR}/m_random.c"
    "${DG_DIR}/p_ceilng.c"
    "${DG_DIR}/p_doors.c"
    "${DG_DIR}/p_enemy.c"
    "${DG_DIR}/p_floor.c"
    "${DG_DIR}/p_inter.c"
    "${DG_DIR}/p_lights.c"
    "${DG_DIR}/p_map.c"
    "${DG_DIR}/p_maputl.c"
    "${DG_DIR}/p_mobj.c"
    "${DG_DIR}/p_plats.c"
    "${DG_DIR}/p_pspr.c"
    "${DG_DIR}/p_saveg.c"
    "${DG_DIR}/p_setup.c"
    "${DG_DIR}/p_sight.c"
    "${DG_DIR}/p_spec.c"
    "${DG_DIR}/p_switch.c"
    "${DG_DIR}/p_telept.c"
    "${DG_DIR}/p_tick.c"
    "${DG_DIR}/p_user.c"
    "${DG_DIR}/r_bsp.c"
    "${DG_DIR}/r_data.c"
    "${DG_DIR}/r_draw.c"
    "${DG_DIR}/r_main.c"
    "${DG_DIR}/r_plane.c"
    "${DG_DIR}/r_segs.c"
    "${DG_DIR}/r_sky.c"
    "${DG_DIR}/r_things.c"
    "${DG_DIR}/sha1.c"
    "${DG_DIR}/sounds.c"
    "${DG_DIR}/statdump.c"
    "${DG_DIR}/st_lib.c"
    "${DG_DIR}/st_stuff.c"
    "${DG_DIR}/s_sound.c"
    "${DG_DIR}/tables.c"
    "${DG_DIR}/v_video.c"
    "${DG_DIR}/wi_stuff.c"
    "${DG_DIR}/w_checksum.c"
    "${DG_DIR}/w_file.c"
    "${DG_DIR}/w_main.c"
    "${DG_DIR}/w_wad.c"
    "${DG_DIR}/z_zone.c"
    "${DG_DIR}/w_file_stdc.c"
    "${DG_DIR}/i_input.c"
    "${DG_DIR}/i_video.c"
    "${DG_DIR}/doomgeneric.c"
    src/doom/doom_hooks.c
)

add_library(doomgeneric_lib STATIC ${DOOMGENERIC_SOURCES})

target_include_directories(doomgeneric_lib PUBLIC
    "${DG_DIR}"
)

set_target_properties(doomgeneric_lib PROPERTIES
    C_STANDARD 11
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS ON
)

if(MSVC)
    target_compile_options(doomgeneric_lib PRIVATE /W0 /O2)
    target_compile_definitions(doomgeneric_lib PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(doomgeneric_lib PRIVATE -w -O2)
endif()

# ---------------------------------------------------------------------------
# Main executable
# ---------------------------------------------------------------------------
add_executable(SoftwareGPU
    src/main.cpp
    src/platform/Window.cpp
    src/doom/DoomBridge.cpp
)

target_include_directories(SoftwareGPU PRIVATE
    "${SDL2_INCLUDE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${DG_DIR}"
)

target_compile_definitions(SoftwareGPU PRIVATE
    SDL_MAIN_HANDLED
)

target_link_libraries(SoftwareGPU PRIVATE
    SoftwareGPUCore
    doomgeneric_lib
    "${SDL2_LIBRARY}"
)

if(MSVC)
    target_compile_options(SoftwareGPU PRIVATE /W4 /O2)
else()
    target_compile_options(SoftwareGPU PRIVATE -Wall -Wextra -Wpedantic -O2)
endif()

# ---------------------------------------------------------------------------
# Unit tests
# ---------------------------------------------------------------------------
enable_testing()

foreach(test_name test_framebuffer test_rasterizer test_depth_buffer)
    add_executable(${test_name} tests/${test_name}.cpp)
    target_link_libraries(${test_name} PRIVATE SoftwareGPUCore)
    if(MSVC)
        target_compile_options(${test_name} PRIVATE /W4)
    else()
        target_compile_options(${test_name} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME ${test_name} COMMAND ${test_name})
endforeach()
