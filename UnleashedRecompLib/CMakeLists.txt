project("UnleashedRecompLib")

set(UNLEASHED_RECOMP_SHADER_CACHE_SOURCE "shader/shader_cache.cpp")
if (UNLEASHED_RECOMP_SWITCH AND UNLEASHED_RECOMP_SWITCH_EXTERNAL_SHADERS)
    set(UNLEASHED_RECOMP_SHADER_CACHE_SOURCE "shader/shader_cache.h") # (gpu/deko3d_port.cpp reads them from a file)
elseif (UNLEASHED_RECOMP_SWITCH)
    # Made by tools/deko3d/pack_shaders.py; it embeds deko3d_shaders.bin.
    set(UNLEASHED_RECOMP_SHADER_CACHE_SOURCE "shader/shader_cache_deko3d.cpp")
    if (NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/shader/shader_cache_deko3d.cpp")
        message(FATAL_ERROR "Missing shader/shader_cache_deko3d.cpp: run tools/deko3d/pack_shaders.py.")
    endif()
    set_source_files_properties("shader/shader_cache_deko3d.cpp" PROPERTIES
        OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shader/deko3d_shaders.bin;${CMAKE_CURRENT_SOURCE_DIR}/shader/deko3d_variants.bin" SKIP_PRECOMPILE_HEADERS ON
        COMPILE_OPTIONS "-Wa,-I${CMAKE_CURRENT_SOURCE_DIR}/shader")
endif()
add_compile_options(
    -fno-strict-aliasing
)

if (WIN32)
    add_compile_options(/fp:strict)
elseif (CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-ffp-model=strict>)
elseif (CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-frounding-math>)
endif()

if (UNLEASHED_RECOMP_SWITCH AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    # The guest never sees the host's errno or floating-point exception flags, so the recompiled code
    # does not need to preserve them: -fno-math-errno turns sqrt() into a single fsqrt instead of a
    # check plus a possible libm call per square root, and -fno-trapping-math lets GCC if-convert
    # floating-point code (FP traps are disabled on the host anyway). Neither changes any value:
    # rounding is still honoured (-frounding-math), and no fast-math reassociation is enabled.
    add_compile_options(
        $<$<COMPILE_LANGUAGE:CXX>:-fno-math-errno>
        $<$<COMPILE_LANGUAGE:CXX>:-fno-trapping-math>
    )

    # AArch64 GCC keeps a frame pointer by default: every non-leaf recompiled function set up x29 and
    # could not use it as a register. The recompiled code keeps many guest registers in host registers,
    # so it gets x29 back. Only here: the port's own code keeps frame pointers for crash backtraces.
    add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-fomit-frame-pointer>)
endif()

if (UNLEASHED_RECOMP_SWITCH)
    set(UNLEASHED_RECOMP_HOST_TOOLS_DIR "${CMAKE_SOURCE_DIR}/build/host-tools" CACHE PATH "Directory containing host-side generation tools.")
    set(UNLEASHED_RECOMP_HOST_X_DECOMPRESS "${UNLEASHED_RECOMP_HOST_TOOLS_DIR}/tools/x_decompress/x_decompress" CACHE FILEPATH "Host x_decompress executable.")
    set(UNLEASHED_RECOMP_HOST_XENON_RECOMP "${UNLEASHED_RECOMP_HOST_TOOLS_DIR}/tools/XenonRecomp/XenonRecomp/XenonRecomp" CACHE FILEPATH "Host XenonRecomp executable.")
    # tools/build-switch.sh generates ppc/ itself (step 4, and only when ppc/ is missing), then edits the
    # sources (tools/switch-direct-calls.py). The tool and ppc_context.h are rewritten by every patch
    # step, so depending on them made CMake regenerate all of ppc/ (and drop those edits) on every build.
    # [Switch] Round 15: CMake never runs XenonRecomp itself. A newer SWA.toml, or a build folder with no
    # record of the rule, made ninja run it again in step 6, without the code generation pass, direct
    # calls or XenonRecomp's environment modes (explicit multiply-adds, fewer mode switches), over the
    # sources step 4 had made; build-switch.sh regenerates ppc/ when the TOML changes instead.
    set(UNLEASHED_RECOMP_XENON_RECOMP_COMMAND
        "${CMAKE_COMMAND}" -E echo "UnleashedRecompLib/ppc comes from tools/build-switch.sh (step 4), not from CMake"
    )
    set(UNLEASHED_RECOMP_XENON_RECOMP_DEPENDS "")
    set(UNLEASHED_RECOMP_PPC_CONTEXT_DEPENDS "")
    set(UNLEASHED_RECOMP_X_DECOMPRESS_COMMAND "${UNLEASHED_RECOMP_HOST_X_DECOMPRESS}")
    set(UNLEASHED_RECOMP_X_DECOMPRESS_DEPENDS "${UNLEASHED_RECOMP_HOST_X_DECOMPRESS}")
else()
    target_compile_definitions(XenonRecomp PRIVATE
        XENON_RECOMP_CONFIG_FILE_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/config/SWA.toml\"
        XENON_RECOMP_HEADER_FILE_PATH=\"${UNLEASHED_RECOMP_TOOLS_ROOT}/XenonRecomp/XenonUtils/ppc_context.h\")
    set(UNLEASHED_RECOMP_XENON_RECOMP_COMMAND "$<TARGET_FILE:XenonRecomp>")
    set(UNLEASHED_RECOMP_PPC_CONTEXT_DEPENDS "${UNLEASHED_RECOMP_TOOLS_ROOT}/XenonRecomp/XenonUtils/ppc_context.h")
    set(UNLEASHED_RECOMP_X_DECOMPRESS_COMMAND "$<TARGET_FILE:x_decompress>")
    set(UNLEASHED_RECOMP_XENOS_RECOMP_COMMAND "$<TARGET_FILE:XenosRecomp>")
endif()

if (UNLEASHED_RECOMP_SWITCH_BASE_CODE)
    set(UNLEASHED_RECOMP_PPC_RECOMPILED_SOURCES "") # (their own target, below)
else()
    set(UNLEASHED_RECOMP_PPC_RECOMPILED_SOURCES
        "${CMAKE_CURRENT_SOURCE_DIR}/${UNLEASHED_RECOMP_PPC_DIR}/ppc_config.h"
        "${CMAKE_CURRENT_SOURCE_DIR}/${UNLEASHED_RECOMP_PPC_DIR}/ppc_context.h"
        "${CMAKE_CURRENT_SOURCE_DIR}/${UNLEASHED_RECOMP_PPC_DIR}/ppc_func_mapping.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/${UNLEASHED_RECOMP_PPC_DIR}/ppc_recomp_shared.h"
    )

    foreach(i RANGE 0 260)
        list(APPEND UNLEASHED_RECOMP_PPC_RECOMPILED_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/${UNLEASHED_RECOMP_PPC_DIR}/ppc_recomp.${i}.cpp")
    endforeach()
endif()

add_custom_command(
    OUTPUT
        "${CMAKE_CURRENT_SOURCE_DIR}/private/default_patched.xex"
        ${UNLEASHED_RECOMP_PPC_RECOMPILED_SOURCES}
    COMMAND
        ${UNLEASHED_RECOMP_XENON_RECOMP_COMMAND}
    DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/private/default.xex"
        "${CMAKE_CURRENT_SOURCE_DIR}/private/default.xexp"
        "${CMAKE_CURRENT_SOURCE_DIR}/config/SWA.toml"
        ${UNLEASHED_RECOMP_PPC_CONTEXT_DEPENDS}
        ${UNLEASHED_RECOMP_XENON_RECOMP_DEPENDS}
    USES_TERMINAL
)

add_custom_command(
    OUTPUT
        "${CMAKE_CURRENT_SOURCE_DIR}/private/shader_decompressed.ar"
    COMMAND
        ${UNLEASHED_RECOMP_X_DECOMPRESS_COMMAND} "${CMAKE_CURRENT_SOURCE_DIR}/private/shader.ar" "${CMAKE_CURRENT_SOURCE_DIR}/private/shader_decompressed.ar"
    DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/private/shader.ar"
        ${UNLEASHED_RECOMP_X_DECOMPRESS_DEPENDS}
)

set(XENOS_RECOMP_ROOT "${UNLEASHED_RECOMP_TOOLS_ROOT}/XenosRecomp/XenosRecomp")
set(XENOS_RECOMP_INCLUDE "${XENOS_RECOMP_ROOT}/shader_common.h")

file(GLOB XENOS_RECOMP_SOURCES
    "${XENOS_RECOMP_ROOT}/*.h"
    "${XENOS_RECOMP_ROOT}/*.cpp"
)

# The Switch gets its shaders from tools/deko3d/game_shaders.py and pack_shaders.py.
if (NOT UNLEASHED_RECOMP_SWITCH)
    target_compile_definitions(XenosRecomp PRIVATE
        XENOS_RECOMP_INPUT=\"${CMAKE_CURRENT_SOURCE_DIR}/private\"
        XENOS_RECOMP_OUTPUT=\"${CMAKE_CURRENT_SOURCE_DIR}/shader/shader_cache.cpp\"
        XENOS_RECOMP_INCLUDE_INPUT=\"${XENOS_RECOMP_INCLUDE}\"
        UNLEASHED_RECOMP
    )

    add_custom_command(
        OUTPUT
            "${CMAKE_CURRENT_SOURCE_DIR}/shader/shader_cache.cpp"
        COMMAND
            ${UNLEASHED_RECOMP_XENOS_RECOMP_COMMAND}
        DEPENDS
            "${CMAKE_CURRENT_SOURCE_DIR}/private/default_patched.xex"
            "${CMAKE_CURRENT_SOURCE_DIR}/private/shader_decompressed.ar"
            ${XENOS_RECOMP_SOURCES}
            ${XENOS_RECOMP_INCLUDE}
        USES_TERMINAL
    )
endif()

add_library(UnleashedRecompLib 
    ${UNLEASHED_RECOMP_PPC_RECOMPILED_SOURCES}
    "shader/shader_cache.h"
    "${UNLEASHED_RECOMP_SHADER_CACHE_SOURCE}"
)
# With the base's code and the shaders in a file of their own only headers are left in it, which name no language.
set_target_properties(UnleashedRecompLib PROPERTIES LINKER_LANGUAGE CXX)

target_include_directories(UnleashedRecompLib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_include_directories(UnleashedRecompLib PRIVATE "${UNLEASHED_RECOMP_TOOLS_ROOT}/XenonRecomp/thirdparty/simde")
target_precompile_headers(UnleashedRecompLib PUBLIC "${UNLEASHED_RECOMP_PPC_DIR}/ppc_recomp_shared.h")

if (UNLEASHED_RECOMP_SWITCH AND UNLEASHED_RECOMP_SWITCH_BASE_CODE)
    # The game's code of the base's generator and rules. An object library, not a part of the archive above: a machine copy is the strong
    # symbol of a function whose generated form is a weak one, and in an archive the linker would take whichever it met first.
    set(_base "${CMAKE_CURRENT_SOURCE_DIR}/ppc_base")
    file(GLOB _base_code CONFIGURE_DEPENDS "${_base}/renut_recomp.*.cpp")
    file(GLOB _base_copies CONFIGURE_DEPENDS "${_base}/hot_shard_*.cpp")
    if (NOT _base_code)
        message(FATAL_ERROR "No ppc_base/renut_recomp.*.cpp: run tools/base-codegen/generate.sh.")
    endif()
    if (NOT UNLEASHED_RECOMP_SWITCH_BASE_CODE_COPIES)
        set(_base_copies "")
    endif()
    add_library(UnleashedRecompBaseCode OBJECT ${_base_code} "${_base}/renut_init.cpp" ${_base_copies}
        base/cpu/quiet_calls_switch.cpp) # (the base's, unchanged: the text loops' shared halves, called from the generated code)
    include(base/definitions.cmake) # the base's own switches, as its Switch builds have them
    target_compile_definitions(UnleashedRecompBaseCode PRIVATE ${UNLEASHED_RECOMP_BASE_DEFINITIONS})
    target_compile_options(UnleashedRecompBaseCode PRIVATE -O3 -mearly-ra=none -ftls-model=local-exec -ffp-contract=off -fno-strict-aliasing -fno-math-errno -fomit-frame-pointer
        -mno-outline-atomics)
    target_include_directories(UnleashedRecompBaseCode PRIVATE "${_base}" "${CMAKE_CURRENT_SOURCE_DIR}/base" "${CMAKE_CURRENT_SOURCE_DIR}/base/include"
        "${UNLEASHED_RECOMP_TOOLS_ROOT}/XenonRecomp/thirdparty" "${UNLEASHED_RECOMP_TOOLS_ROOT}/XenonRecomp/thirdparty/simde")
    target_precompile_headers(UnleashedRecompBaseCode PRIVATE "${_base}/renut_pch.h")
    target_include_directories(UnleashedRecompLib PUBLIC "${_base}" "${CMAKE_CURRENT_SOURCE_DIR}/base" "${CMAKE_CURRENT_SOURCE_DIR}/base/include"
        "${UNLEASHED_RECOMP_TOOLS_ROOT}/XenonRecomp/thirdparty")
endif()
