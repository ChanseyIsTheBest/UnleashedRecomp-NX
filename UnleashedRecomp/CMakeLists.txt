project("UnleashedRecomp")

if (UNLEASHED_RECOMP_SWITCH)
endif()

if (WIN32)
    option(UNLEASHED_RECOMP_D3D12 "Add D3D12 support for rendering" ON)
endif()

if (CMAKE_SYSTEM_NAME MATCHES "Linux")
    option(UNLEASHED_RECOMP_FLATPAK "Configure the build for Flatpak compatibility." OFF)
endif()

function(BIN2C)
    cmake_parse_arguments(BIN2C_ARGS "" "TARGET_OBJ;SOURCE_FILE;DEST_FILE;ARRAY_NAME;COMPRESSION_TYPE" "" ${ARGN})

    if(NOT BIN2C_ARGS_TARGET_OBJ)
        message(FATAL_ERROR "TARGET_OBJ not specified.")
    endif()

    if(NOT BIN2C_ARGS_SOURCE_FILE)
        message(FATAL_ERROR "SOURCE_FILE not specified.")
    endif()

    if(NOT BIN2C_ARGS_DEST_FILE)
        set(BIN2C_ARGS_DEST_FILE "${BIN2C_ARGS_SOURCE_FILE}")
    endif()

    if(NOT BIN2C_ARGS_COMPRESSION_TYPE)
        set(BIN2C_ARGS_COMPRESSION_TYPE "none")
    endif()

    if (UNLEASHED_RECOMP_SWITCH)
        set(BIN2C_COMMAND "${UNLEASHED_RECOMP_HOST_FILE_TO_C}")
    else()
        set(BIN2C_COMMAND "$<TARGET_FILE:file_to_c>")
    endif()

    add_custom_command(OUTPUT "${BIN2C_ARGS_DEST_FILE}.c"
        COMMAND ${BIN2C_COMMAND} "${BIN2C_ARGS_SOURCE_FILE}" "${BIN2C_ARGS_ARRAY_NAME}" "${BIN2C_ARGS_COMPRESSION_TYPE}" "${BIN2C_ARGS_DEST_FILE}.c" "${BIN2C_ARGS_DEST_FILE}.h"
        DEPENDS "${BIN2C_ARGS_SOURCE_FILE}" ${BIN2C_COMMAND}
        BYPRODUCTS "${BIN2C_ARGS_DEST_FILE}.h"
        COMMENT "Generating binary header for ${BIN2C_ARGS_SOURCE_FILE}..."
    )

    set_source_files_properties(${BIN2C_ARGS_DEST_FILE}.c PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
    target_sources(${BIN2C_ARGS_TARGET_OBJ} PRIVATE ${BIN2C_ARGS_DEST_FILE}.c)
endfunction()

add_compile_options(
    -fno-strict-aliasing
    -Wno-switch
    -Wno-unused-function
    -Wno-unused-variable
    -Wno-unused-but-set-variable
    -Wno-void-pointer-to-int-cast
    -Wno-int-to-void-pointer-cast
    -Wno-invalid-offsetof
    -Wno-null-arithmetic
    -Wno-null-conversion
    -Wno-tautological-undefined-compare
)

if (WIN32)
    add_compile_options(/fp:strict)
elseif (CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-ffp-model=strict>)
elseif (CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-frounding-math>)
endif()

add_compile_definitions(
    SDL_MAIN_HANDLED
    _DISABLE_CONSTEXPR_MUTEX_CONSTRUCTOR # Microsoft wtf?
    _CRT_SECURE_NO_WARNINGS)

set(UNLEASHED_RECOMP_PRECOMPILED_HEADERS
    "stdafx.h"
)

set(UNLEASHED_RECOMP_KERNEL_CXX_SOURCES
    "kernel/imports.cpp"
    "kernel/xdm.cpp"
    "kernel/heap.cpp"
    "kernel/memory.cpp"
    "kernel/base_rules_check.cpp"
    "kernel/xam.cpp"
    "kernel/io/file_system.cpp"
)

set(UNLEASHED_RECOMP_LOCALE_CXX_SOURCES
    "locale/config_locale.cpp"
    "locale/locale.cpp"
)

if (UNLEASHED_RECOMP_SWITCH)
    set(UNLEASHED_RECOMP_OS_CXX_SOURCES
        "os/switch/logger_switch.cpp"
        "os/switch/media_switch.cpp"
        "os/switch/egl_switch_stubs.c"
        "os/switch/perf_switch.cpp"
        "os/switch/overlay_switch.cpp"
        "os/switch/pgo_switch.cpp"
        "os/switch/cpu_profiler_switch.cpp"
        "os/switch/stall_watch_switch.cpp"
        "os/switch/thread_shaker_switch.cpp"
        "os/switch/memory_trail_switch.cpp"
        "os/switch/crash_switch.cpp"
        "os/switch/lzx_switch.cpp"
        "os/switch/process_switch.cpp"
        "os/switch/runtime_switch.cpp"
        "os/switch/user_switch.cpp"
        "os/switch/version_switch.cpp"
    )
    set_source_files_properties("os/switch/egl_switch_stubs.c" PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
    list(APPEND UNLEASHED_RECOMP_OS_CXX_SOURCES "gpu/deko3d_port.cpp" "gpu/deko3d_cmaa2.cpp" "gpu/deko3d_upscale.cpp" "gpu/deko3d_smooth.cpp"
        "gpu/deko3d_fsr3.cpp")
    if (UNLEASHED_RECOMP_SWITCH_EXTERNAL_SHADERS)
        list(APPEND UNLEASHED_RECOMP_OS_CXX_SOURCES "gpu/shader_file.cpp" "os/switch/message_switch.cpp")
        set_source_files_properties("gpu/shader_file.cpp" "os/switch/message_switch.cpp" PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
    endif()
    # Includes <switch.h>, whose type names collide with parts of stdafx.h.
    set_source_files_properties("os/switch/perf_switch.cpp" "os/switch/overlay_switch.cpp" "os/switch/pgo_switch.cpp" "os/switch/cpu_profiler_switch.cpp" "os/switch/stall_watch_switch.cpp" "os/switch/thread_shaker_switch.cpp" "os/switch/memory_trail_switch.cpp" "os/switch/crash_switch.cpp" PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
    set_source_files_properties("os/switch/memory_trail_switch.cpp" PROPERTIES INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/os/switch/renut")
elseif (WIN32)
    set(UNLEASHED_RECOMP_OS_CXX_SOURCES
        "os/win32/logger_win32.cpp"
        "os/win32/media_win32.cpp"
        "os/win32/process_win32.cpp"
        "os/win32/user_win32.cpp"
        "os/win32/version_win32.cpp"
    )
elseif (CMAKE_SYSTEM_NAME MATCHES "Linux")
    set(UNLEASHED_RECOMP_OS_CXX_SOURCES
        "os/linux/logger_linux.cpp"
        "os/linux/media_linux.cpp"
        "os/linux/process_linux.cpp"
        "os/linux/user_linux.cpp"
        "os/linux/version_linux.cpp"
    )
elseif (APPLE)
    set(UNLEASHED_RECOMP_OS_CXX_SOURCES
        "os/macos/logger_macos.cpp"
        "os/macos/media_macos.cpp"
        "os/macos/process_macos.cpp"
        "os/macos/user_macos.cpp"
        "os/macos/version_macos.cpp"
    )
endif()

set(UNLEASHED_RECOMP_CPU_CXX_SOURCES
    "cpu/guest_thread.cpp"
    "cpu/miss_trace.cpp"
    "cpu/base_code.cpp"
)

set(UNLEASHED_RECOMP_GPU_CXX_SOURCES
    "gpu/video.cpp"
    "gpu/imgui/imgui_common.cpp"
    "gpu/imgui/imgui_font_builder.cpp"
    "gpu/imgui/imgui_snapshot.cpp"
)

set(UNLEASHED_RECOMP_APU_CXX_SOURCES
    "apu/audio.cpp"
    "apu/embedded_player.cpp"
    "apu/driver/sdl2_driver.cpp"
)

set(UNLEASHED_RECOMP_HID_CXX_SOURCES
    "hid/hid.cpp"
    "hid/input_script.cpp"
)
if (UNLEASHED_RECOMP_SWITCH)
    list(APPEND UNLEASHED_RECOMP_HID_CXX_SOURCES
        "hid/driver/switch_hid.cpp"
    )
else()
    list(APPEND UNLEASHED_RECOMP_HID_CXX_SOURCES
        "hid/driver/sdl_hid.cpp"
    )
endif()

set(UNLEASHED_RECOMP_PATCHES_CXX_SOURCES
    "patches/aspect_ratio_patches.cpp"
    "patches/audio_patches.cpp"
    "patches/camera_patches.cpp"
    "patches/CGameModeStageTitle_patches.cpp"
    "patches/CHudPause_patches.cpp"
    "patches/CTitleStateIntro_patches.cpp"
    "patches/CTitleStateMenu_patches.cpp"
    "patches/fps_patches.cpp"
    "patches/frontend_listener.cpp"
    "patches/input_patches.cpp"
    "patches/inspire_patches.cpp"
    "patches/misc_patches.cpp"
    "patches/movie_hevc_patches.cpp"
    "patches/message_dispatch.cpp"
    "patches/native_hot_patches.cpp"
    "patches/native_r15.cpp"
    "patches/native_scene.cpp"
    "patches/native_r15_pool.cpp"
    "patches/native_r15_material.cpp"
    "patches/native_r15_localized.cpp"
    "patches/audio_dsp_patches.cpp"
    "patches/object_patches.cpp"
    "patches/player_patches.cpp"
    "patches/resident_patches.cpp"
    "patches/sound_opus_patches.cpp"
    "patches/video_patches.cpp"
)

if (UNLEASHED_RECOMP_SWITCH AND UNLEASHED_RECOMP_SWITCH_BASE_CODE)
    # Both are this port's earlier machine copies and nothing else: the base's copies stand for the same functions.
    list(REMOVE_ITEM UNLEASHED_RECOMP_PATCHES_CXX_SOURCES "patches/native_r15_localized.cpp" "patches/audio_dsp_patches.cpp")
endif()

set(UNLEASHED_RECOMP_UI_CXX_SOURCES
    "ui/achievement_menu.cpp"
    "ui/achievement_overlay.cpp"
    "ui/black_bar.cpp"
    "ui/button_guide.cpp"
    "ui/fader.cpp"
    "ui/game_window.cpp"
    "ui/imgui_utils.cpp"
    "ui/installer_wizard.cpp"
    "ui/message_window.cpp"
    "ui/options_menu.cpp"
    "ui/options_menu_thumbnails.cpp"
    "ui/tv_static.cpp"
)

set(UNLEASHED_RECOMP_INSTALL_CXX_SOURCES
    "install/installer.cpp"
    "install/iso_file_system.cpp"
    "install/update_checker.cpp"
    "install/xcontent_file_system.cpp"
    "install/hashes/apotos_shamar.cpp"
    "install/hashes/chunnan.cpp"
    "install/hashes/empire_city_adabat.cpp"
    "install/hashes/game.cpp"
    "install/hashes/holoska.cpp"
    "install/hashes/mazuri.cpp"
    "install/hashes/spagonia.cpp"
    "install/hashes/update.cpp"
)

set(UNLEASHED_RECOMP_USER_CXX_SOURCES
    "user/achievement_data.cpp"
    "user/achievement_manager.cpp"
    "user/config.cpp"
    "user/registry.cpp"
    "user/paths.cpp"
    "user/persistent_data.cpp"
    "user/persistent_storage_manager.cpp"
)

set(UNLEASHED_RECOMP_MOD_CXX_SOURCES
    "mod/mod_loader.cpp"
)

# The smaller game files (docs/SWITCH-DEKO3D.md, "Smaller game files"): their readers know nothing of the game, so that tools/media can
# test them on a PC. media/base has what the readers taken from the renut ultimate base ask of its SDK.
set(UNLEASHED_RECOMP_MEDIA_CXX_SOURCES
    "media/archive_file.cpp"
    "media/common.cpp"
    "media/lz4_blocks.cpp"
    "media/movie_file.cpp"
    "media/sound_file.cpp"
    "media/sound_player.cpp"
    "media/stand_in.cpp"
)
set_source_files_properties(${UNLEASHED_RECOMP_MEDIA_CXX_SOURCES} PROPERTIES SKIP_PRECOMPILE_HEADERS ON
    INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/media/base")

set(UNLEASHED_RECOMP_THIRDPARTY_SOURCES
    "${UNLEASHED_RECOMP_THIRDPARTY_ROOT}/imgui/backends/imgui_impl_sdl2.cpp"
    "${UNLEASHED_RECOMP_THIRDPARTY_ROOT}/imgui/imgui.cpp"
    "${UNLEASHED_RECOMP_THIRDPARTY_ROOT}/imgui/imgui_demo.cpp"
    "${UNLEASHED_RECOMP_THIRDPARTY_ROOT}/imgui/imgui_draw.cpp"
    "${UNLEASHED_RECOMP_THIRDPARTY_ROOT}/imgui/imgui_tables.cpp"
    "${UNLEASHED_RECOMP_THIRDPARTY_ROOT}/imgui/imgui_widgets.cpp"
    "${UNLEASHED_RECOMP_THIRDPARTY_ROOT}/implot/implot.cpp"
    "${UNLEASHED_RECOMP_THIRDPARTY_ROOT}/implot/implot_demo.cpp"
    "${UNLEASHED_RECOMP_THIRDPARTY_ROOT}/implot/implot_items.cpp"
)

set(UNLEASHED_RECOMP_THIRDPARTY_INCLUDES
    "${UNLEASHED_RECOMP_THIRDPARTY_ROOT}/concurrentqueue"
    "${UNLEASHED_RECOMP_THIRDPARTY_ROOT}/ddspp"
    "${UNLEASHED_RECOMP_THIRDPARTY_ROOT}/imgui"
    "${UNLEASHED_RECOMP_THIRDPARTY_ROOT}/implot"
    "${UNLEASHED_RECOMP_THIRDPARTY_ROOT}/json/include"
    "${UNLEASHED_RECOMP_THIRDPARTY_ROOT}/magic_enum/include"
    "${UNLEASHED_RECOMP_THIRDPARTY_ROOT}/stb"
    "${UNLEASHED_RECOMP_THIRDPARTY_ROOT}/unordered_dense/include"
    "${UNLEASHED_RECOMP_TOOLS_ROOT}/bc_diff"
)

set_source_files_properties(${UNLEASHED_RECOMP_THIRDPARTY_SOURCES} PROPERTIES SKIP_PRECOMPILE_HEADERS ON)

set(UNLEASHED_RECOMP_CXX_SOURCES
    "app.cpp"
    "exports.cpp"
    "main.cpp"
    "misc_impl.cpp"
    "preload_executable.cpp"
    "sdl_listener.cpp"
    "stdafx.cpp"
    "version.cpp"
    
    ${UNLEASHED_RECOMP_KERNEL_CXX_SOURCES}
    ${UNLEASHED_RECOMP_LOCALE_CXX_SOURCES}
    ${UNLEASHED_RECOMP_OS_CXX_SOURCES}
    ${UNLEASHED_RECOMP_CPU_CXX_SOURCES}
    ${UNLEASHED_RECOMP_GPU_CXX_SOURCES}
    ${UNLEASHED_RECOMP_APU_CXX_SOURCES}
    ${UNLEASHED_RECOMP_HID_CXX_SOURCES}
    ${UNLEASHED_RECOMP_PATCHES_CXX_SOURCES}
    ${UNLEASHED_RECOMP_UI_CXX_SOURCES}
    ${UNLEASHED_RECOMP_INSTALL_CXX_SOURCES}
    ${UNLEASHED_RECOMP_USER_CXX_SOURCES}
    ${UNLEASHED_RECOMP_MOD_CXX_SOURCES}
    ${UNLEASHED_RECOMP_MEDIA_CXX_SOURCES}
    ${UNLEASHED_RECOMP_THIRDPARTY_SOURCES}
)

include("version.cmake")

set(VERSION_TXT "${PROJECT_SOURCE_DIR}/res/version.txt")

# Only show Git info and build type if not Release.
set(SHOW_GIT_INFO_AND_BUILD_TYPE 0)
if (NOT ${CMAKE_BUILD_TYPE} MATCHES "Release")
    set(SHOW_GIT_INFO_AND_BUILD_TYPE 1)
endif()

GenerateVersionSources(
    OUTPUT_DIR ${PROJECT_SOURCE_DIR}
    VERSION_TXT ${VERSION_TXT}
    H_TEMPLATE "${PROJECT_SOURCE_DIR}/res/version.h.template"
    CXX_TEMPLATE "${PROJECT_SOURCE_DIR}/res/version.cpp.template"
    BUILD_TYPE ${CMAKE_BUILD_TYPE}
    SHOW_GIT_INFO ${SHOW_GIT_INFO_AND_BUILD_TYPE}
    SHOW_BUILD_TYPE ${SHOW_GIT_INFO_AND_BUILD_TYPE}
)

if (WIN32)
    # Create binary version number for Win32 integer attributes.
    CreateVersionString(
        VERSION_TXT ${VERSION_TXT}
        OUTPUT_CSV 1
        OUTPUT_VAR WIN32_VERSION_BINARY
    )

    # Create string version number for Win32 detailed attributes.
    CreateVersionString(
        VERSION_TXT ${VERSION_TXT}
        BUILD_TYPE ${CMAKE_BUILD_TYPE}
        SHOW_GIT_INFO ${SHOW_GIT_INFO_AND_BUILD_TYPE}
        SHOW_BUILD_TYPE ${SHOW_GIT_INFO_AND_BUILD_TYPE}
        OUTPUT_VAR WIN32_VERSION_STRING
    )

    # Set Win32 icon path.
    set(WIN32_ICON_PATH "${PROJECT_SOURCE_DIR}/../UnleashedRecompResources/images/game_icon.ico")

    configure_file("res/win32/res.rc.template" "${CMAKE_BINARY_DIR}/res.rc" @ONLY)
    add_executable(UnleashedRecomp ${UNLEASHED_RECOMP_CXX_SOURCES} "${CMAKE_BINARY_DIR}/res.rc")

    # Hide console for release configurations.
    if (${CMAKE_BUILD_TYPE} MATCHES "Release")
        target_link_options(UnleashedRecomp PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
    endif()
elseif (APPLE)
    # Create version number for app bundle.
    CreateVersionString(
        VERSION_TXT ${VERSION_TXT}
        OUTPUT_VAR MACOS_BUNDLE_VERSION
    )

    add_executable(UnleashedRecomp MACOSX_BUNDLE
        ${UNLEASHED_RECOMP_CXX_SOURCES}
        res/macos/game_icon.icns
    )
    set_source_files_properties(res/macos/game_icon.icns PROPERTIES
        MACOSX_PACKAGE_LOCATION Resources)
    set_target_properties(UnleashedRecomp PROPERTIES
        OUTPUT_NAME "Unleashed Recompiled"
        MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/res/macos/MacOSXBundleInfo.plist.in
        MACOSX_BUNDLE_GUI_IDENTIFIER hedge-dev.UnleashedRecomp
        MACOSX_BUNDLE_BUNDLE_NAME "Unleashed Recompiled"
        MACOSX_BUNDLE_BUNDLE_VERSION ${MACOS_BUNDLE_VERSION}
        MACOSX_BUNDLE_SHORT_VERSION_STRING ${MACOS_BUNDLE_VERSION}
        MACOSX_BUNDLE_ICON_FILE "game_icon.icns"
    )

else()
    add_executable(UnleashedRecomp ${UNLEASHED_RECOMP_CXX_SOURCES})
endif()

if (UNLEASHED_RECOMP_FLATPAK)
    target_compile_definitions(UnleashedRecomp PRIVATE 
        "UNLEASHED_RECOMP_FLATPAK"
        "GAME_INSTALL_DIRECTORY=\"/var/data\""
    )
endif()

if (UNLEASHED_RECOMP_SWITCH)
    set(UNLEASHED_RECOMP_HOST_TOOLS_DIR "${CMAKE_SOURCE_DIR}/build/host-tools" CACHE PATH "Directory containing host-side generation tools.")
    set(UNLEASHED_RECOMP_HOST_FILE_TO_C "${UNLEASHED_RECOMP_HOST_TOOLS_DIR}/tools/file_to_c/file_to_c" CACHE FILEPATH "Host file_to_c executable.")
    set(UNLEASHED_RECOMP_HOST_X_DECOMPRESS "${UNLEASHED_RECOMP_HOST_TOOLS_DIR}/tools/x_decompress/x_decompress" CACHE FILEPATH "Host x_decompress executable.")
    set(UNLEASHED_RECOMP_HOST_XENON_RECOMP "${UNLEASHED_RECOMP_HOST_TOOLS_DIR}/tools/XenonRecomp/XenonRecomp/XenonRecomp" CACHE FILEPATH "Host XenonRecomp executable.")
    set(UNLEASHED_RECOMP_HOST_XENOS_RECOMP "${UNLEASHED_RECOMP_HOST_TOOLS_DIR}/tools/XenosRecomp/XenosRecomp/XenosRecomp" CACHE FILEPATH "Host XenosRecomp executable.")

    target_compile_definitions(UnleashedRecomp PRIVATE
        "UNLEASHED_RECOMP_SWITCH"
        "__SWITCH__"
        "NX"
        "IMGUI_DISABLE_DEFAULT_SHELL_FUNCTIONS"
    )
    if (UNLEASHED_RECOMP_SWITCH_EXTERNAL_SHADERS)
        target_compile_definitions(UnleashedRecomp PRIVATE UNLEASHED_RECOMP_EXTERNAL_SHADERS UNLEASHED_RECOMP_SHADER_CHAIN=${UNLEASHED_RECOMP_SHADER_CHAIN})
    endif()
    # No GAME_INSTALL_DIRECTORY: the game folder is the NRO's own folder, found at run time (user/paths.h,
    # os/switch/process_switch.cpp), so the NRO works from any folder of the SD card.
endif()

find_package(CURL REQUIRED)

if (UNLEASHED_RECOMP_D3D12)
    find_package(directx-headers CONFIG REQUIRED)
    find_package(directx12-agility CONFIG REQUIRED)
    target_compile_definitions(UnleashedRecomp PRIVATE UNLEASHED_RECOMP_D3D12)

    file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/D3D12)
    add_custom_command(TARGET UnleashedRecomp POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_PROPERTY:Microsoft::DirectX12-Core,IMPORTED_LOCATION_RELEASE> $<TARGET_FILE_DIR:UnleashedRecomp>/D3D12
        COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_PROPERTY:Microsoft::DirectX12-Layers,IMPORTED_LOCATION_DEBUG> $<TARGET_FILE_DIR:UnleashedRecomp>/D3D12
        COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_PROPERTY:Microsoft::DirectXShaderCompiler,IMPORTED_LOCATION> $<TARGET_FILE_DIR:UnleashedRecomp>
        COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_PROPERTY:Microsoft::DXIL,IMPORTED_LOCATION> $<TARGET_FILE_DIR:UnleashedRecomp>
        COMMAND_EXPAND_LISTS
    )

    target_link_libraries(UnleashedRecomp PRIVATE
        Microsoft::DirectXShaderCompiler
        Microsoft::DXIL
        dxgi
    )
endif()

if (WIN32)
    target_link_libraries(UnleashedRecomp PRIVATE
        comctl32
        dwmapi
        ntdll
        Shcore
        Synchronization
        winmm
        windowsapp
    )
endif()

target_link_libraries(UnleashedRecomp PRIVATE
    fmt::fmt
    libzstd_static
    msdf-atlas-gen::msdf-atlas-gen
    nfd::nfd
    o1heap
    XenonUtils
    SDL2::SDL2-static
    SDL2_mixer
    tomlplusplus::tomlplusplus
    UnleashedRecompLib
    xxHash::xxhash
    CURL::libcurl
    plume
)

if (UNLEASHED_RECOMP_SWITCH AND UNLEASHED_RECOMP_SWITCH_NATIVE_GUARD)
    set_property(SOURCE "patches/native_scene.cpp" APPEND PROPERTY COMPILE_DEFINITIONS UNLEASHED_NATIVE_GUARD) # (tools/native_guard.py first)
endif()

if (UNLEASHED_RECOMP_SWITCH AND UNLEASHED_RECOMP_SWITCH_BASE_CODE)
    target_link_libraries(UnleashedRecomp PRIVATE UnleashedRecompBaseCode)
    set_target_properties(UnleashedRecomp UnleashedRecompLib UnleashedRecompBaseCode PROPERTIES CXX_STANDARD 23) # the base's headers
    if (UNLEASHED_RECOMP_SWITCH_BASE_CODE_GUARD)
        target_sources(UnleashedRecomp PRIVATE "cpu/base_code_guard.cpp")
        get_target_property(_definitions UnleashedRecompBaseCode COMPILE_DEFINITIONS) # (it reads the same headers as the copies)
        set_source_files_properties("cpu/base_code_guard.cpp" PROPERTIES SKIP_PRECOMPILE_HEADERS ON COMPILE_DEFINITIONS "${_definitions}")
    endif()
endif()

# The block decoders of NAME.lz4b, as the base builds them: LZ4 1.10.0 (BSD-2) and ZXC 0.15.0 (BSD-3) without its file pipeline and its
# choice of the processor at run time (NEON is its baseline here).
set(UNLEASHED_RECOMP_ZXC "${UNLEASHED_RECOMP_THIRDPARTY_ROOT}/zxc")
add_library(UnleashedRecompBlockCodecs STATIC
    "${UNLEASHED_RECOMP_ZXC}/src/lib/zxc_common.c"
    "${UNLEASHED_RECOMP_ZXC}/src/lib/zxc_pivco_tables.c"
    "${UNLEASHED_RECOMP_ZXC}/src/lib/zxc_dict.c"
    "${UNLEASHED_RECOMP_ZXC}/src/lib/zxc_dispatch.c"
    "${UNLEASHED_RECOMP_ZXC}/src/lib/zxc_pstream.c"
    "${UNLEASHED_RECOMP_ZXC}/src/lib/zxc_seekable.c"
    "${UNLEASHED_RECOMP_ZXC}/src/lib/zxc_compress.c"
    "${UNLEASHED_RECOMP_ZXC}/src/lib/zxc_decompress.c"
    "${UNLEASHED_RECOMP_ZXC}/src/lib/zxc_huffman.c"
    "${UNLEASHED_RECOMP_THIRDPARTY_ROOT}/lz4/lz4.c"
)
set_target_properties(UnleashedRecompBlockCodecs PROPERTIES C_STANDARD 11)
target_compile_definitions(UnleashedRecompBlockCodecs PUBLIC ZXC_STATIC_DEFINE PRIVATE ZXC_ONLY_DEFAULT ZXC_FUNCTION_SUFFIX=_default RENUT_ZXC_SMALL)
target_include_directories(UnleashedRecompBlockCodecs
    PUBLIC "${UNLEASHED_RECOMP_ZXC}/include" "${UNLEASHED_RECOMP_THIRDPARTY_ROOT}/lz4"
    PRIVATE "${UNLEASHED_RECOMP_ZXC}/src/lib" "${UNLEASHED_RECOMP_ZXC}/src/lib/vendors")
target_link_libraries(UnleashedRecomp PRIVATE UnleashedRecompBlockCodecs)

# Frame generation (gpu/lsfg): the renut ultimate base's, with lsfg-deko3d (PalindromicBreadLoaf, GPL-3.0-or-later; its runtime subset) and,
# for making its shaders on the console from the player's own Lossless.dll, SPIRV-Cross's GLSL back end (thirdparty/spirv-cross/README-renut.md).
# Neither that file nor anything made from it is in this tree or in the program.
if (UNLEASHED_RECOMP_SWITCH)
    set(_lsfg_dir "${UNLEASHED_RECOMP_THIRDPARTY_ROOT}/lsfg-deko3d")
    add_library(UnleashedRecompLsfg STATIC
        "${_lsfg_dir}/src/binding.cpp" "${_lsfg_dir}/src/cache_format.cpp" "${_lsfg_dir}/src/cache_load.cpp" "${_lsfg_dir}/src/cache_store.cpp"
        "${_lsfg_dir}/src/dksh.cpp" "${_lsfg_dir}/src/error.cpp" "${_lsfg_dir}/src/image_graph.cpp" "${_lsfg_dir}/src/layout.cpp"
        "${_lsfg_dir}/src/pe_resources.cpp" "${_lsfg_dir}/src/schedule.cpp" "${_lsfg_dir}/src/sha256.cpp" "${_lsfg_dir}/src/shader_set.cpp"
        "${_lsfg_dir}/src/spirv_module.cpp")
    target_include_directories(UnleashedRecompLsfg PUBLIC "${_lsfg_dir}/include")
    target_compile_features(UnleashedRecompLsfg PUBLIC cxx_std_20)

    set(_spirv_cross_dir "${UNLEASHED_RECOMP_THIRDPARTY_ROOT}/spirv-cross")
    add_library(UnleashedRecompLsfgPrepare STATIC
        "gpu/lsfg/lsfg_dxbc.cpp" "gpu/lsfg/lsfg_prepare.cpp" "gpu/lsfg/lsfg_translate.cpp"
        "${_spirv_cross_dir}/spirv_cfg.cpp" "${_spirv_cross_dir}/spirv_cross.cpp" "${_spirv_cross_dir}/spirv_cross_parsed_ir.cpp"
        "${_spirv_cross_dir}/spirv_glsl.cpp" "${_spirv_cross_dir}/spirv_parser.cpp")
    target_include_directories(UnleashedRecompLsfgPrepare PRIVATE "${_spirv_cross_dir}")
    target_link_libraries(UnleashedRecompLsfgPrepare PUBLIC UnleashedRecompLsfg)

    target_sources(UnleashedRecomp PRIVATE "gpu/lsfg/lsfg_port.cpp" "gpu/lsfg/lsfg_port_switch.cpp" "gpu/lsfg/lsfg_present.cpp"
        "gpu/lsfg/lsfg_light_draw.cpp" "gpu/lsfg/lsfg_console_cache.cpp")
    # Include <switch.h>. (Their include folder is theirs alone: the other sources' commands stay as they are.)
    set_source_files_properties("gpu/lsfg/lsfg_port_switch.cpp" "gpu/lsfg/lsfg_present.cpp" "gpu/lsfg/lsfg_light_draw.cpp"
        "gpu/lsfg/lsfg_console_cache.cpp" PROPERTIES SKIP_PRECOMPILE_HEADERS ON INCLUDE_DIRECTORIES "${_lsfg_dir}/include")
    target_link_libraries(UnleashedRecomp PRIVATE "$<LINK_ONLY:UnleashedRecompLsfgPrepare>" "$<LINK_ONLY:UnleashedRecompLsfg>")
endif()

# The H.265 movies' decoder: the base's nxvideo (after culdcept-nx), devkitPro's FFmpeg 7.1 with averne's nvtegra (the Switch's video decoder)
# linked with a small shim into one object whose only global names are nxv_*. Without that FFmpeg the movies play as they are.
if (UNLEASHED_RECOMP_SWITCH)
    set(_nxv_dkp "$ENV{DEVKITPRO}")
    if (DEFINED DEVKITPRO)
        set(_nxv_dkp "${DEVKITPRO}")
    endif()
    set(_nxv_libs "${_nxv_dkp}/portlibs/switch")
    if (EXISTS "${_nxv_libs}/include/libavutil/hwcontext_nvtegra.h" AND EXISTS "${_nxv_libs}/lib/libavcodec.a")
        set(_nxv_source "${UNLEASHED_RECOMP_THIRDPARTY_ROOT}/nxvideo")
        set(_nxv_out "${CMAKE_BINARY_DIR}/nxvideo")
        file(MAKE_DIRECTORY "${_nxv_out}")
        set(_nxv_keep)
        foreach(_name nxv_open_with nxv_codec_hevc nxv_codec_h264 nxv_codec_wmv3 nxv_decode nxv_flush nxv_close nxv_is_hw nxv_version nxv_stats nxv_options)
            list(APPEND _nxv_keep "--keep-global-symbol=${_name}")
        endforeach()
        add_custom_command(OUTPUT "${_nxv_out}/nxvideo.o"
            COMMAND "${CMAKE_C_COMPILER}" -O2 -ffunction-sections -fdata-sections -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft
                -ftls-model=local-exec -fPIE -D__SWITCH__ -DNX -D_GNU_SOURCE "-I${_nxv_libs}/include" "-I${_nxv_dkp}/libnx/include"
                -c "${_nxv_source}/nxvideo.c" -o "${_nxv_out}/shim.o"
            COMMAND "${CMAKE_LINKER}" -r -o "${_nxv_out}/full.o" "${_nxv_out}/shim.o"
                --start-group "${_nxv_libs}/lib/libavcodec.a" "${_nxv_libs}/lib/libavutil.a" --end-group
            COMMAND "${CMAKE_OBJCOPY}" ${_nxv_keep} "${_nxv_out}/full.o" "${_nxv_out}/nxvideo.o"
            DEPENDS "${_nxv_source}/nxvideo.c" "${_nxv_source}/nxvideo.h" "${_nxv_source}/nxvideo_less.h" "${_nxv_source}/qpel_one.h"
            COMMENT "nxvideo: FFmpeg 7.1 with nvtegra in one object"
            VERBATIM)
        set_source_files_properties("${_nxv_out}/nxvideo.o" PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)
        add_library(UnleashedRecompNxvideo STATIC "${_nxv_out}/nxvideo.o")
        set_target_properties(UnleashedRecompNxvideo PROPERTIES LINKER_LANGUAGE C)
        target_include_directories(UnleashedRecompNxvideo INTERFACE "${_nxv_source}")
        target_link_libraries(UnleashedRecomp PRIVATE UnleashedRecompNxvideo)
        target_sources(UnleashedRecomp PRIVATE "os/switch/movie_player_switch.cpp")
        set_source_files_properties("os/switch/movie_player_switch.cpp" PROPERTIES SKIP_PRECOMPILE_HEADERS ON) # <switch.h>
        set_source_files_properties("os/switch/movie_player_switch.cpp" "patches/movie_hevc_patches.cpp" PROPERTIES
            COMPILE_DEFINITIONS UNLEASHED_RECOMP_NXVIDEO)
        message(STATUS "Switch: the H.265 movies' decoder (thirdparty/nxvideo)")
    else()
        message(STATUS "Switch: no FFmpeg with nvtegra in devkitPro (switch-ffmpeg): no H.265 movies")
    endif()
endif()

if (UNLEASHED_RECOMP_SWITCH)
    target_link_libraries(UnleashedRecomp PRIVATE nx)

    # The build ID main.cpp prints first in stderr.log, as a generated header (a -D would not match the
    # precompiled header). Rewritten only when it changes.
    set(UNLEASHED_RECOMP_SWITCH_GENERATED_DIR "${CMAKE_BINARY_DIR}/generated")
    file(CONFIGURE OUTPUT "${UNLEASHED_RECOMP_SWITCH_GENERATED_DIR}/switch_build_id.h"
        CONTENT "#pragma once\n#define UNLEASHED_RECOMP_SWITCH_BUILD_ID \"@UNLEASHED_RECOMP_SWITCH_BUILD_ID@\"\n" @ONLY)
    target_include_directories(UnleashedRecomp PRIVATE "${UNLEASHED_RECOMP_SWITCH_GENERATED_DIR}")

    # Link-time and profile-guided optimisation, as the renut ultimate base does them (its app/CMakeLists.txt; docs/SWITCH-DEKO3D.md,
    # "Training"): for the game's code, the port and the deko3d back end.
    #   generate: an instrumented build; the game writes its counts to pgo-deko3d/session_<N>.stream beside the NRO (os/switch/pgo_switch.cpp)
    #   use:      the build with the profile that tools/pgo_merge.py made of those files in UNLEASHED_RECOMP_SWITCH_PGO_DIR
    # Both from the same sources at the same path: GCC finds a function in a profile by its file's path and its line.
    set(_opt_targets UnleashedRecompLib UnleashedRecomp plume)
    if (TARGET UnleashedRecompBaseCode)
        list(APPEND _opt_targets UnleashedRecompBaseCode)
    endif()

    if (UNLEASHED_RECOMP_SWITCH_LTO)
        foreach(_target ${_opt_targets})
            target_compile_options(${_target} PRIVATE "$<$<COMPILE_LANGUAGE:C,CXX>:-flto;-fno-fat-lto-objects>")
            # xxHash's default way to read a word breaks the aliasing rules; inlined into a key's function it gave wrong keys (nfsmw-nx).
            target_compile_definitions(${_target} PRIVATE XXH_FORCE_MEMORY_ACCESS=0)
        endforeach()
        target_link_options(UnleashedRecomp PRIVATE -flto=${UNLEASHED_RECOMP_SWITCH_LTO_JOBS} -flto-partition=balanced -ffp-contract=off
            -fno-strict-aliasing)
        # Not visible to LTO: names used by assembly outside a function, a __wrap_ function, embedded files.
        set_property(SOURCE "${CMAKE_SOURCE_DIR}/thirdparty/plume-deko3d/plume_deko3d.cpp" TARGET_DIRECTORY plume
            APPEND PROPERTY COMPILE_OPTIONS -fno-lto)
        set_property(SOURCE "${CMAKE_SOURCE_DIR}/UnleashedRecompLib/shader/shader_cache_deko3d.cpp"
            "${CMAKE_SOURCE_DIR}/UnleashedRecompLib/base/cpu/quiet_calls_switch.cpp" TARGET_DIRECTORY UnleashedRecompLib
            APPEND PROPERTY COMPILE_OPTIONS -fno-lto)
    endif()

    # -fprofile-prefix-path makes each profile file's name relative to the build folder, in the PC's own form. -fno-profile-values is
    # mandatory: libgcov's value profiler reads TLS through tpidr_el0, which is 0 with libnx's -mtp=soft.
    set(UNLEASHED_RECOMP_SWITCH_PGO "" CACHE STRING "Switch PGO: empty, generate or use")
    set(UNLEASHED_RECOMP_SWITCH_PGO_DIR "${CMAKE_SOURCE_DIR}/pgo-deko3d" CACHE PATH "Folder of the profile (.gcda files)")
    if (UNLEASHED_RECOMP_SWITCH_PGO)
        get_filename_component(_pgo_dir "${UNLEASHED_RECOMP_SWITCH_PGO_DIR}" ABSOLUTE)
        file(TO_NATIVE_PATH "${_pgo_dir}" _pgo_native)
        file(TO_NATIVE_PATH "${CMAKE_BINARY_DIR}" _pgo_prefix)
        if (UNLEASHED_RECOMP_SWITCH_PGO STREQUAL "generate")
            set(_pgo_options "-fprofile-generate=${_pgo_native}" "-fprofile-prefix-path=${_pgo_prefix}" -fno-profile-values
                -fprofile-update=single -fprofile-info-section=gcov_info)
            target_compile_definitions(UnleashedRecomp PRIVATE UNLEASHED_RECOMP_PGO_GENERATE=1)
        elseif (UNLEASHED_RECOMP_SWITCH_PGO STREQUAL "use")
            file(GLOB _pgo_files "${_pgo_dir}/*.gcda")
            if (NOT _pgo_files)
                message(FATAL_ERROR "UNLEASHED_RECOMP_SWITCH_PGO=use: no profile in ${_pgo_dir} (tools/pgo_merge.py)")
            endif()
            # tools/pgo_merge.py leaves the hash of the sources' path: from another path most of the profile is dropped without a word.
            string(SUBSTRING "${CMAKE_SOURCE_DIR}" 0 1 _pgo_drive)
            string(SUBSTRING "${CMAKE_SOURCE_DIR}" 1 -1 _pgo_rest)
            string(TOUPPER "${_pgo_drive}" _pgo_drive)
            string(SHA256 _pgo_here "${_pgo_drive}${_pgo_rest}")
            if (EXISTS "${_pgo_dir}/source_root.sha256")
                file(STRINGS "${_pgo_dir}/source_root.sha256" _pgo_there LIMIT_COUNT 1)
                if (NOT _pgo_there STREQUAL _pgo_here)
                    message(FATAL_ERROR "UNLEASHED_RECOMP_SWITCH_PGO=use: the profile was trained by a build of sources at another path than ${CMAKE_SOURCE_DIR}")
                endif()
            endif()
            # -fprofile-correction: the counts were taken without atomic updates while several threads ran the same code.
            set(_pgo_options "-fprofile-use=${_pgo_native}" "-fprofile-prefix-path=${_pgo_prefix}" -fprofile-correction
                -fno-profile-values -fprofile-partial-training -Wno-missing-profile -Wno-coverage-mismatch)
            if (TARGET UnleashedRecompBaseCode)
                # The inliner's limits for the game's code with a profile: the base's (from sa2-nx's measurements).
                target_compile_options(UnleashedRecompBaseCode PRIVATE --param=max-inline-insns-auto=64 --param=inline-unit-growth=12)
            endif()
        else()
            message(FATAL_ERROR "UNLEASHED_RECOMP_SWITCH_PGO must be empty, generate or use (is '${UNLEASHED_RECOMP_SWITCH_PGO}')")
        endif()
        message(STATUS "Switch PGO: ${UNLEASHED_RECOMP_SWITCH_PGO} (${_pgo_dir})")
        foreach(_target ${_opt_targets})
            target_compile_options(${_target} PRIVATE "$<$<COMPILE_LANGUAGE:C,CXX>:${_pgo_options}>")
        endforeach()
        target_link_options(UnleashedRecomp PRIVATE ${_pgo_options})
    endif()

    # A/B experiment from nfsmw-nx: -O3 bloats the recompiled code and the Cortex-A57 has a 48 KB
    # instruction cache; -O2 gives smaller code. Measure both before keeping it.
    option(UNLEASHED_RECOMP_SWITCH_RECOMP_O2 "Compile the recompiled game code with -O2 instead of -O3." OFF)
    if (UNLEASHED_RECOMP_SWITCH_RECOMP_O2)
        target_compile_options(UnleashedRecompLib PRIVATE -O2)
    endif()
endif()

target_include_directories(UnleashedRecomp PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    "${CMAKE_CURRENT_SOURCE_DIR}/api"
    ${UNLEASHED_RECOMP_THIRDPARTY_INCLUDES}
)

if (CMAKE_SYSTEM_NAME MATCHES "Linux")
    find_package(X11 REQUIRED)
    target_include_directories(UnleashedRecomp PRIVATE ${X11_INCLUDE_DIR})
    target_link_libraries(UnleashedRecomp PRIVATE ${X11_LIBRARIES})
endif()

target_precompile_headers(UnleashedRecomp PUBLIC ${UNLEASHED_RECOMP_PRECOMPILED_HEADERS})

function(compile_shader FILE_PATH TARGET_NAME)
    set(FILE_PATH ${CMAKE_CURRENT_SOURCE_DIR}/gpu/shader/${FILE_PATH}.hlsl)
    cmake_path(GET FILE_PATH STEM VARIABLE_NAME)
    if (UNLEASHED_RECOMP_D3D12)
        add_custom_command(
            OUTPUT ${FILE_PATH}.dxil.h
            COMMAND ${DIRECTX_DXC_TOOL} -T ${TARGET_NAME} -HV 2021 -all-resources-bound -Wno-ignored-attributes -Fh ${FILE_PATH}.dxil.h ${FILE_PATH} -Vn g_${VARIABLE_NAME}_dxil
            DEPENDS ${FILE_PATH}
        )
        target_sources(UnleashedRecomp PRIVATE ${FILE_PATH}.dxil.h)
    endif()
    if (UNLEASHED_RECOMP_SWITCH)
        if (NOT EXISTS ${FILE_PATH}.deko3d.h)
            message(FATAL_ERROR "Missing ${FILE_PATH}.deko3d.h: run tools/deko3d/app_shaders.py.")
        endif()
        target_sources(UnleashedRecomp PRIVATE ${FILE_PATH}.deko3d.h)
    endif()
endfunction()

function(compile_vertex_shader FILE_PATH)
    compile_shader(${FILE_PATH} vs_6_0)
endfunction()

function(compile_pixel_shader FILE_PATH)
    compile_shader(${FILE_PATH} ps_6_0)
endfunction()

compile_pixel_shader(blend_color_alpha_ps)
compile_vertex_shader(copy_vs)
compile_vertex_shader(copy_conditional_vs)
compile_pixel_shader(copy_color_ps)
compile_pixel_shader(copy_depth_ps)
compile_pixel_shader(csd_filter_ps)
compile_vertex_shader(csd_no_tex_vs)
compile_vertex_shader(csd_vs)
compile_pixel_shader(enhanced_motion_blur_ps)
compile_pixel_shader(gaussian_blur_3x3)
compile_pixel_shader(gaussian_blur_5x5)
compile_pixel_shader(gaussian_blur_7x7)
compile_pixel_shader(gaussian_blur_9x9)
compile_pixel_shader(gamma_correction_ps)
compile_pixel_shader(imgui_ps)
compile_vertex_shader(imgui_vs)
compile_pixel_shader(movie_ps)
compile_vertex_shader(movie_vs)
compile_pixel_shader(resolve_msaa_color_2x)
compile_pixel_shader(resolve_msaa_color_4x)
compile_pixel_shader(resolve_msaa_color_8x)
compile_pixel_shader(resolve_msaa_depth_2x)
compile_pixel_shader(resolve_msaa_depth_4x)
compile_pixel_shader(resolve_msaa_depth_8x)

set(RESOURCES_SOURCE_PATH "${PROJECT_SOURCE_DIR}/../UnleashedRecompResources")
set(RESOURCES_OUTPUT_PATH "${PROJECT_SOURCE_DIR}/res")

## Miscellaneous ##
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/bc_diff/button_bc_diff.bin" DEST_FILE "${RESOURCES_OUTPUT_PATH}/bc_diff/button_bc_diff.bin" ARRAY_NAME "g_button_bc_diff" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/font/im_font_atlas.bin" DEST_FILE "${RESOURCES_OUTPUT_PATH}/font/im_font_atlas.bin" ARRAY_NAME "g_im_font_atlas" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/font/im_font_atlas.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/font/im_font_atlas.dds" ARRAY_NAME "g_im_font_atlas_texture" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/achievements_menu/trophy.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/achievements_menu/trophy.dds" ARRAY_NAME "g_trophy" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/common/controller.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/common/controller.dds" ARRAY_NAME "g_controller" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/common/general_window.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/common/general_window.dds" ARRAY_NAME "g_general_window" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/common/hedge-dev.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/common/hedge-dev.dds" ARRAY_NAME "g_hedgedev" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/common/kbm.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/common/kbm.dds" ARRAY_NAME "g_kbm" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/common/select.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/common/select.dds" ARRAY_NAME "g_select" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/common/light.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/common/light.dds" ARRAY_NAME "g_light" COMPRESSION_TYPE "zstd")

## Installer ##
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/installer/arrow_circle.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/installer/arrow_circle.dds" ARRAY_NAME "g_arrow_circle" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/installer/install_001.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/installer/install_001.dds" ARRAY_NAME "g_install_001" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/installer/install_002.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/installer/install_002.dds" ARRAY_NAME "g_install_002" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/installer/install_003.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/installer/install_003.dds" ARRAY_NAME "g_install_003" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/installer/install_004.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/installer/install_004.dds" ARRAY_NAME "g_install_004" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/installer/install_005.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/installer/install_005.dds" ARRAY_NAME "g_install_005" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/installer/install_006.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/installer/install_006.dds" ARRAY_NAME "g_install_006" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/installer/install_007.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/installer/install_007.dds" ARRAY_NAME "g_install_007" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/installer/install_008.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/installer/install_008.dds" ARRAY_NAME "g_install_008" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/installer/miles_electric_icon.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/installer/miles_electric_icon.dds" ARRAY_NAME "g_miles_electric_icon" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/installer/pulse_install.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/installer/pulse_install.dds" ARRAY_NAME "g_pulse_install" COMPRESSION_TYPE "zstd")

## Options Menu ##
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/achievement_notifications.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/achievement_notifications.dds" ARRAY_NAME "g_achievement_notifications" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/allow_background_input_ps.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/allow_background_input_ps.dds" ARRAY_NAME "g_allow_background_input_ps" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/allow_background_input_xb.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/allow_background_input_xb.dds" ARRAY_NAME "g_allow_background_input_xb" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/antialiasing_none.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/antialiasing_none.dds" ARRAY_NAME "g_antialiasing_none" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/antialiasing_2x.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/antialiasing_2x.dds" ARRAY_NAME "g_antialiasing_2x" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/antialiasing_4x.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/antialiasing_4x.dds" ARRAY_NAME "g_antialiasing_4x" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/antialiasing_8x.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/antialiasing_8x.dds" ARRAY_NAME "g_antialiasing_8x" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/aspect_ratio.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/aspect_ratio.dds" ARRAY_NAME "g_aspect_ratio" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/battle_theme.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/battle_theme.dds" ARRAY_NAME "g_battle_theme" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/brightness.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/brightness.dds" ARRAY_NAME "g_brightness" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/channel_stereo.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/channel_stereo.dds" ARRAY_NAME "g_channel_stereo" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/channel_surround.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/channel_surround.dds" ARRAY_NAME "g_channel_surround" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/control_tutorial_ps.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/control_tutorial_ps.dds" ARRAY_NAME "g_control_tutorial_ps" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/control_tutorial_xb.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/control_tutorial_xb.dds" ARRAY_NAME "g_control_tutorial_xb" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/controller_icons.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/controller_icons.dds" ARRAY_NAME "g_controller_icons" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/default.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/default.dds" ARRAY_NAME "g_default" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/effects_volume.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/effects_volume.dds" ARRAY_NAME "g_effects_volume" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/fps.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/fps.dds" ARRAY_NAME "g_fps" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/fullscreen.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/fullscreen.dds" ARRAY_NAME "g_fullscreen" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/gi_texture_filtering_bilinear.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/gi_texture_filtering_bilinear.dds" ARRAY_NAME "g_gi_texture_filtering_bilinear" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/gi_texture_filtering_bicubic.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/gi_texture_filtering_bicubic.dds" ARRAY_NAME "g_gi_texture_filtering_bicubic" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/hints.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/hints.dds" ARRAY_NAME "g_hints" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/horizontal_camera.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/horizontal_camera.dds" ARRAY_NAME "g_horizontal_camera" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/language.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/language.dds" ARRAY_NAME "g_language" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/master_volume.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/master_volume.dds" ARRAY_NAME "g_master_volume" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/monitor.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/monitor.dds" ARRAY_NAME "g_monitor" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/motion_blur_off.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/motion_blur_off.dds" ARRAY_NAME "g_motion_blur_off" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/motion_blur_original.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/motion_blur_original.dds" ARRAY_NAME "g_motion_blur_original" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/motion_blur_enhanced.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/motion_blur_enhanced.dds" ARRAY_NAME "g_motion_blur_enhanced" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/movie_scale_fit.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/movie_scale_fit.dds" ARRAY_NAME "g_movie_scale_fit" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/movie_scale_fill.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/movie_scale_fill.dds" ARRAY_NAME "g_movie_scale_fill" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/music_attenuation.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/music_attenuation.dds" ARRAY_NAME "g_music_attenuation" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/music_volume.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/music_volume.dds" ARRAY_NAME "g_music_volume" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/shadow_resolution_x512.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/shadow_resolution_x512.dds" ARRAY_NAME "g_shadow_resolution_x512" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/shadow_resolution_x1024.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/shadow_resolution_x1024.dds" ARRAY_NAME "g_shadow_resolution_x1024" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/shadow_resolution_x2048.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/shadow_resolution_x2048.dds" ARRAY_NAME "g_shadow_resolution_x2048" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/shadow_resolution_x4096.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/shadow_resolution_x4096.dds" ARRAY_NAME "g_shadow_resolution_x4096" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/shadow_resolution_x8192.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/shadow_resolution_x8192.dds" ARRAY_NAME "g_shadow_resolution_x8192" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/time_transition_ps.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/time_transition_ps.dds" ARRAY_NAME "g_time_of_day_transition_playstation" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/time_transition_xb.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/time_transition_xb.dds" ARRAY_NAME "g_time_of_day_transition_xbox" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/transparency_antialiasing_false.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/transparency_antialiasing_false.dds" ARRAY_NAME "g_transparency_antialiasing_false" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/transparency_antialiasing_true.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/transparency_antialiasing_true.dds" ARRAY_NAME "g_transparency_antialiasing_true" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/ui_alignment_centre.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/ui_alignment_centre.dds" ARRAY_NAME "g_ui_alignment_centre" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/ui_alignment_edge.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/ui_alignment_edge.dds" ARRAY_NAME "g_ui_alignment_edge" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/vertical_camera.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/vertical_camera.dds" ARRAY_NAME "g_vertical_camera" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/voice_language.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/voice_language.dds" ARRAY_NAME "g_voice_language" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/vibration_ps.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/vibration_ps.dds" ARRAY_NAME "g_vibration_ps" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/vibration_xb.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/vibration_xb.dds" ARRAY_NAME "g_vibration_xb" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/vsync_on.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/vsync_on.dds" ARRAY_NAME "g_vsync_on" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/vsync_off.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/vsync_off.dds" ARRAY_NAME "g_vsync_off" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/window_size.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/window_size.dds" ARRAY_NAME "g_window_size" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/thumbnails/xbox_color_correction.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/thumbnails/xbox_color_correction.dds" ARRAY_NAME "g_xbox_color_correction" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/miles_electric.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/miles_electric.dds" ARRAY_NAME "g_miles_electric" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/options_static.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/options_static.dds" ARRAY_NAME "g_options_static" COMPRESSION_TYPE "zstd")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/options_menu/options_static_flash.dds" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/options_menu/options_static_flash.dds" ARRAY_NAME "g_options_static_flash" COMPRESSION_TYPE "zstd")

## Game Icon ##
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/game_icon.bmp" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/game_icon.bmp" ARRAY_NAME "g_game_icon")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/images/game_icon_night.bmp" DEST_FILE "${RESOURCES_OUTPUT_PATH}/images/game_icon_night.bmp" ARRAY_NAME "g_game_icon_night")

## Audio ##
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/music/installer.ogg" DEST_FILE "${RESOURCES_OUTPUT_PATH}/music/installer.ogg" ARRAY_NAME "g_installer_music")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/sounds/sys_worldmap_cursor.ogg" DEST_FILE "${RESOURCES_OUTPUT_PATH}/sounds/sys_worldmap_cursor.ogg" ARRAY_NAME "g_sys_worldmap_cursor")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/sounds/sys_worldmap_finaldecide.ogg" DEST_FILE "${RESOURCES_OUTPUT_PATH}/sounds/sys_worldmap_finaldecide.ogg" ARRAY_NAME "g_sys_worldmap_finaldecide")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/sounds/sys_actstg_pausecansel.ogg" DEST_FILE "${RESOURCES_OUTPUT_PATH}/sounds/sys_actstg_pausecansel.ogg" ARRAY_NAME "g_sys_actstg_pausecansel")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/sounds/sys_actstg_pausecursor.ogg" DEST_FILE "${RESOURCES_OUTPUT_PATH}/sounds/sys_actstg_pausecursor.ogg" ARRAY_NAME "g_sys_actstg_pausecursor")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/sounds/sys_actstg_pausedecide.ogg" DEST_FILE "${RESOURCES_OUTPUT_PATH}/sounds/sys_actstg_pausedecide.ogg" ARRAY_NAME "g_sys_actstg_pausedecide")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/sounds/sys_actstg_pausewinclose.ogg" DEST_FILE "${RESOURCES_OUTPUT_PATH}/sounds/sys_actstg_pausewinclose.ogg" ARRAY_NAME "g_sys_actstg_pausewinclose")
BIN2C(TARGET_OBJ UnleashedRecomp SOURCE_FILE "${RESOURCES_SOURCE_PATH}/sounds/sys_actstg_pausewinopen.ogg" DEST_FILE "${RESOURCES_OUTPUT_PATH}/sounds/sys_actstg_pausewinopen.ogg" ARRAY_NAME "g_sys_actstg_pausewinopen")
