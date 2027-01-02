#!/usr/bin/env bash
# The deko3d build of the Switch port, from an MSYS2 or Git shell with devkitPro's clang64 cmake and ninja.
#
#   tools/deko3d/build.sh [ninja target ...]
#
# The last step of tools/build-switch.sh alone, for working on the port: ppc/ has to be there already (its steps 1-4), and
# the shaders for deko3d (docs/SWITCH-DEKO3D.md).
#   HOST_TOOLS    folder of build-switch.sh's host tools (default build/host-tools)
#   BUILD_DIR     default build/switch-deko3d
#   DEKO3D_DEBUG  1: links libdeko3dd (deko3d checks its input)
#   JOBS          default 12
#   BASE_RULES    1: ppc_rules/ (tools/switch-base-rules.py) in place of ppc/; 2: and every changed load checked
#   BASE_CODE     1: ppc_base/ (tools/base-codegen) in place of ppc/, with the machine copies; 2: without them;
#                 3: a test build that runs each copy and its original and compares them (cpu/base_code_guard.cpp)
#   NATIVE_GUARD  1: a test build that runs the scene's natives and their originals on the same state and compares them (tools/native_guard.py first)
#   PREDICTOR     1: with BASE_RULES, the base's memory predictor (docs/SWITCH-DEKO3D.md)
#   MISS_TRACE    1: with BASE_RULES, the recorder of the memory predictor's rules (cpu/miss_trace.cpp)
#   EXTERNAL_SHADERS  1: without the game's shaders, which are then read from unleashed_shaders.bin beside the NRO (shader_file.py)
#   LTO           1: link-time optimisation, LTO_JOBS (default 4) pieces side by side
#   PGO           generate: the instrumented build; use: with the profile in PGO_DIR (default pgo-deko3d/; docs/SWITCH-DEKO3D.md, "Training")
#   EXPLICIT_FMA  1 (default): as ppc/ was generated (ppc/codegen.txt)
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/../.."
root="$(pwd -W 2>/dev/null || pwd)"
# A Windows path: clang64's cmake and devkitA64 do not know msys2's /opt/devkitpro.
case "${DEVKITPRO:-}" in ?:*) ;; *) DEVKITPRO=C:/devkitPro ;; esac
: "${HOST_TOOLS:=$root/build/host-tools}" "${BUILD_DIR:=build/switch-deko3d}" "${JOBS:=12}"
: "${LTO:=0}" "${LTO_JOBS:=4}" "${PGO:=}" "${PGO_DIR:=$root/pgo-deko3d}"
: "${EXTERNAL_SHADERS:=0}" "${DEKO3D_DEBUG:=0}" "${EXPLICIT_FMA:=1}" "${BASE_RULES:=0}" "${MISS_TRACE:=0}" "${BASE_CODE:=0}" "${PREDICTOR:=0}" "${NATIVE_GUARD:=0}" "${BUILD_ID:=deko3d $(date '+%Y-%m-%d %H:%M')}"
bin="/$(echo "${DEVKITPRO%%:*}" | tr A-Z a-z)${DEVKITPRO#?:}"
export TMP="${TMP:-$root/$BUILD_DIR}"; export TEMP="$TMP"
export DEVKITPRO PATH="$bin/msys2/clang64/bin:$bin/devkitA64/bin:$bin/tools/bin:$PATH"
onoff() { [ "$1" = 1 ] && echo ON || echo OFF; }
if [ ! -f "$BUILD_DIR/build.ninja" ] || [ "${RECONFIGURE:-0}" = 1 ]; then
  cmake -S . -B "$BUILD_DIR" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE=toolchains/switch-devkitA64.cmake -DCMAKE_BUILD_TYPE=Release -DDEVKITPRO="$DEVKITPRO" \
    -DZSTD_BUILD_SHARED=OFF -DZSTD_BUILD_PROGRAMS=OFF -DUNLEASHED_RECOMP_SWITCH=ON \
    -DPLUME_DEKO3D_DEBUG="$(onoff "$DEKO3D_DEBUG")" \
    -DUNLEASHED_RECOMP_HOST_TOOLS_DIR="$HOST_TOOLS" \
    -DUNLEASHED_RECOMP_HOST_FILE_TO_C="$HOST_TOOLS/tools/file_to_c/file_to_c.exe" \
    -DUNLEASHED_RECOMP_HOST_X_DECOMPRESS="$HOST_TOOLS/tools/x_decompress/x_decompress.exe" \
    -DUNLEASHED_RECOMP_HOST_XENON_RECOMP="$HOST_TOOLS/tools/XenonRecomp/XenonRecomp/XenonRecomp.exe" \
    -DUNLEASHED_RECOMP_SWITCH_O2=ON \
    -DUNLEASHED_RECOMP_SWITCH_BASE_RULES="$([ "$BASE_RULES" = 0 ] && echo OFF || echo ON)" \
    -DUNLEASHED_RECOMP_SWITCH_BASE_RULES_VERIFY="$(onoff "$((BASE_RULES / 2))")" \
    -DUNLEASHED_RECOMP_SWITCH_BASE_CODE="$([ "$BASE_CODE" = 0 ] && echo OFF || echo ON)" \
    -DUNLEASHED_RECOMP_SWITCH_BASE_CODE_COPIES="$([ "$BASE_CODE" = 2 ] && echo OFF || echo ON)" \
    -DUNLEASHED_RECOMP_SWITCH_BASE_CODE_GUARD="$([ "$BASE_CODE" = 3 ] && echo ON || echo OFF)" \
    -DUNLEASHED_RECOMP_SWITCH_PREDICTOR="$(onoff "$PREDICTOR")" \
    -DUNLEASHED_RECOMP_SWITCH_NATIVE_GUARD="$(onoff "$NATIVE_GUARD")" \
    -DUNLEASHED_RECOMP_SWITCH_MISS_TRACE="$(onoff "$MISS_TRACE")" \
    -DUNLEASHED_RECOMP_SWITCH_EXTERNAL_SHADERS="$(onoff "$EXTERNAL_SHADERS")" \
    -DUNLEASHED_RECOMP_SWITCH_LTO="$(onoff "$LTO")" -DUNLEASHED_RECOMP_SWITCH_LTO_JOBS="$LTO_JOBS" \
    -DUNLEASHED_RECOMP_SWITCH_PGO="$PGO" -DUNLEASHED_RECOMP_SWITCH_PGO_DIR="$PGO_DIR" \
    -DUNLEASHED_RECOMP_SWITCH_EXPLICIT_FMA="$(onoff "$EXPLICIT_FMA")" \
    -DUNLEASHED_RECOMP_SWITCH_BUILD_ID="$BUILD_ID"
fi
cmake --build "$BUILD_DIR" -j"$JOBS" --target "${@:-UnleashedRecomp}" -- -k 0
