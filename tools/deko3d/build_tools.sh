#!/usr/bin/env bash
# The PC tools of the shader chain, into build/deko3d-tools: SPIRV-Cross (tools/SPIRV-Cross, Apache-2.0) and uam
# (thirdparty/uam, the compiler the NRO has too: the DKSH is the same). After renut ultimate base's
# tools/deko3d_build_tools.sh.
#
#   tools/deko3d/build_tools.sh        CLANG64: MSYS2's clang64/bin (default C:/devkitPro's)
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/../.."
: "${CLANG64:=/c/devkitPro/msys2/clang64/bin}" "${JOBS:=8}"
: "${CMAKE:=$CLANG64/cmake.exe}" "${NINJA:=$CLANG64/ninja.exe}"
export PATH="$CLANG64:$PATH"
configure() { # $1 source, $2 build folder, $3... options
  "$CMAKE" -S "$1" -B "$2" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_MAKE_PROGRAM="$NINJA" \
    -DCMAKE_SYSTEM_NAME=Windows -DCMAKE_SYSTEM_PROCESSOR=AMD64 \
    -DCMAKE_C_COMPILER="$CLANG64/clang.exe" -DCMAKE_CXX_COMPILER="$CLANG64/clang++.exe" -DCMAKE_EXE_LINKER_FLAGS=-static "${@:3}"
}
configure tools/SPIRV-Cross build/deko3d-tools/spirv-cross -DSPIRV_CROSS_ENABLE_TESTS=OFF -DSPIRV_CROSS_SHARED=OFF -DSPIRV_CROSS_ENABLE_C_API=OFF
"$CMAKE" --build build/deko3d-tools/spirv-cross -j"$JOBS" --target spirv-cross
configure thirdparty/uam build/deko3d-tools/uam
"$CMAKE" --build build/deko3d-tools/uam -j"$JOBS" --target uam_tool
