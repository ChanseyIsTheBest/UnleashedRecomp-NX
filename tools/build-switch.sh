#!/usr/bin/env bash
# One-command Nintendo Switch build for UnleashedRecomp.
#
# Run from an MSYS2 shell. The renderer is deko3d (docs/SWITCH-DEKO3D.md).
#
# Prerequisites:
#   - devkitPro + devkitA64            (DEVKITPRO, default /opt/devkitpro)
#   - MSYS2 CLANGARM64: clang cmake ninja
#   - MSYS2 CLANG64:    clang          (only for the x64 shader tools; see NOTE)
#   - Python 3.14 or later             (PYTHON; it packs the shaders with its own zstd)
#
# Inputs you supply (kept out of the repo):
#   - Game files in UnleashedRecompLib/private/ : default.xex, default.xexp, shader.ar
#
# Usage:
#   tools/build-switch.sh
#
# Performance switches (see docs/SWITCH-PERFORMANCE.md):
#   SWITCH_DIRECT_CALLS=1  (default) rewrite calls between recompiled functions so GCC can inline them
#   SWITCH_LTO=0           (default) set to 1 for link-time optimisation (needs a lot of build RAM)
#   SWITCH_LTO_JOBS=2      parallel LTRANS jobs when SWITCH_LTO=1
#   SWITCH_PGO=            empty (default), "generate" (the instrumented build) or "use" (docs/SWITCH-DEKO3D.md, "Training")
#   SWITCH_PGO_DIR=pgo-deko3d  folder with the profile that tools/pgo_merge.py makes of the recordings
#   SWITCH_RECOMP_O2=0     set to 1 to A/B -O2 instead of -O3 for the recompiled code
#   SWITCH_O2=0            set to 1 to compile all the code with -O2 instead of -O3
#   SWITCH_IPA_PTA=0       set to 1 to compile and link with -fipa-pta (whole-program points-to analysis at the LTO link)
#   SWITCH_LEAF_LOCALS=0   set to 1: leaf functions keep the context's registers in locals (tools/switch-codegen-pass.py)
#   SWITCH_WIDE_DFORM=0    set to 1: register + displacement loads and stores as 64-bit addresses (same; needs the
#                          guard page kernel/memory.cpp reserves)
#   SWITCH_CONST_VMX_TABLES=0  set to 1: VMX byte-order tables as constants, table shuffles as NEON TBL (same)
#   SWITCH_NARROW_BARRIER=0    set to 1: loop barriers on guest memory only (same)
#   SWITCH_INLINE_FP_COMPARE=0 set to 1: the floating-point compare branchless and always inlined (same; a define only)
#   SWITCH_INLINE_MEMCPY=0 set to 1: guest memcpy/memset calls with a constant size as inline builtins, the other
#                          memcpy/memmove/memset calls straight to the C library (same)
#                          Functions with double-precision or vector floating-point arithmetic keep XenonRecomp's code.
#   SWITCH_EXPLICIT_FMA=0  set to 1: the guest's fused multiply-adds as explicit fused operations and everything compiled
#                          with -ffp-contract=off, so every guest operation rounds as on the Xbox 360 and no code
#                          generation option can move a rounding; the codegen pass then also handles the floating-point
#                          functions (XENON_RECOMP_EXPLICIT_FMA; recompiler.h)
#   SWITCH_SCALAR_RSQRT=0  set to 1: vrsqrtefp/vrefp of a dot product as one scalar operation (XENON_RECOMP_SCALAR_RSQRT)
#   SWITCH_FEWER_MODE_SWITCHES=0 1: XenonRecomp keeps a known flush mode for instructions whose result
#                          does not depend on it; 2: also an unknown one, for moves (changes the control flow of
#                          thousands of functions: for a build with a PGO profile collected with it; recompiler.h)
#   SWITCH_CLASSIC_CODEGEN=0  set to 1 to A/B the round-7 code generation: ppc/ generated as before it
#                          (volatile guest memory, all callee-saved stores, FPSCR state per block) and no
#                          hot-function section. ppc/ is regenerated whenever this or the recompiler changes.
#   SWITCH_BUILD_ID=       printed first in stderr.log (default: date, time and the options above)
#
# NOTE: the bundled arm64 DXC emits invalid SPIR-V, so the game's shaders are
# translated by an x86_64 build of XenosRecomp driving the x64 DXC (runs under
# emulation on Windows-ARM). That is why CLANG64 is required. SPIR-V is only a step
# on the way: SPIRV-Cross and uam make the Switch's shader code from it (tools/deko3d).
set -euo pipefail

: "${DEVKITPRO:=/opt/devkitpro}"
# clangarm64 cmake resolves native Windows paths, not the msys /opt mount.
command -v cygpath >/dev/null 2>&1 && DEVKITPRO="$(cygpath -m "$DEVKITPRO")"
JOBS="${JOBS:-$(nproc 2>/dev/null || echo 8)}"
SWITCH_DIRECT_CALLS="${SWITCH_DIRECT_CALLS:-1}"
SWITCH_LTO="${SWITCH_LTO:-0}"
SWITCH_LTO_JOBS="${SWITCH_LTO_JOBS:-2}"
SWITCH_PGO="${SWITCH_PGO:-}"
SWITCH_PGO_DIR="${SWITCH_PGO_DIR:-}"
SWITCH_RECOMP_O2="${SWITCH_RECOMP_O2:-0}"
SWITCH_O2="${SWITCH_O2:-0}"
SWITCH_IPA_PTA="${SWITCH_IPA_PTA:-0}"
SWITCH_CLASSIC_CODEGEN="${SWITCH_CLASSIC_CODEGEN:-0}"
export SWITCH_LEAF_LOCALS="${SWITCH_LEAF_LOCALS:-0}"
export SWITCH_WIDE_DFORM="${SWITCH_WIDE_DFORM:-0}"
export SWITCH_CONST_VMX_TABLES="${SWITCH_CONST_VMX_TABLES:-0}"
export SWITCH_NARROW_BARRIER="${SWITCH_NARROW_BARRIER:-0}"
export SWITCH_INLINE_FP_COMPARE="${SWITCH_INLINE_FP_COMPARE:-0}"
export SWITCH_INLINE_MEMCPY="${SWITCH_INLINE_MEMCPY:-0}"
SWITCH_FEWER_MODE_SWITCHES="${SWITCH_FEWER_MODE_SWITCHES:-0}"
export SWITCH_EXPLICIT_FMA="${SWITCH_EXPLICIT_FMA:-0}"
SWITCH_SCALAR_RSQRT="${SWITCH_SCALAR_RSQRT:-0}"
SWITCH_CODEGEN_PASS="leaf$SWITCH_LEAF_LOCALS-wide$SWITCH_WIDE_DFORM-tables$SWITCH_CONST_VMX_TABLES-barrier$SWITCH_NARROW_BARRIER"
# Round 12 options join the id only when set, so ppc/ folders made by round 11 builds keep their id.
[ "$SWITCH_INLINE_FP_COMPARE" = "1" ] && SWITCH_CODEGEN_PASS="$SWITCH_CODEGEN_PASS-fpcompare1"
[ "$SWITCH_INLINE_MEMCPY" = "1" ] && SWITCH_CODEGEN_PASS="$SWITCH_CODEGEN_PASS-memcpy1"
[ "$SWITCH_FEWER_MODE_SWITCHES" != "0" ] && SWITCH_CODEGEN_PASS="$SWITCH_CODEGEN_PASS-modes$SWITCH_FEWER_MODE_SWITCHES"
[ "$SWITCH_EXPLICIT_FMA" = "1" ] && SWITCH_CODEGEN_PASS="$SWITCH_CODEGEN_PASS-fma1"
[ "$SWITCH_SCALAR_RSQRT" = "1" ] && SWITCH_CODEGEN_PASS="$SWITCH_CODEGEN_PASS-rsqrt1"
if [ -z "${SWITCH_BUILD_ID:-}" ]; then
  SWITCH_BUILD_ID="$(date +%Y%m%d-%H%M)"
  [ "$SWITCH_LTO" = "1" ] && SWITCH_BUILD_ID="$SWITCH_BUILD_ID-lto"
  [ "$SWITCH_CLASSIC_CODEGEN" = "1" ] && SWITCH_BUILD_ID="$SWITCH_BUILD_ID-classic"
  [ -n "$SWITCH_PGO" ] && SWITCH_BUILD_ID="$SWITCH_BUILD_ID-pgo-$SWITCH_PGO"
  [ "$SWITCH_CODEGEN_PASS" != "leaf0-wide0-tables0-barrier0" ] && SWITCH_BUILD_ID="$SWITCH_BUILD_ID-$SWITCH_CODEGEN_PASS"
fi


CLANGARM64="${CLANGARM64:-/c/msys64/clangarm64/bin}"
CLANG64="${CLANG64:-/c/msys64/clang64/bin}"
CMAKE="$CLANGARM64/cmake.exe"
NINJA="$CLANGARM64/ninja.exe"
# The host tools built with that clang (XenonRecomp, x_decompress...) need its runtime DLLs
# (libc++, libunwind) when they run in steps 4 and 5. A CLANGARM64/CLANG64 shell has them on PATH;
# an MSYS shell does not, and the tools then exit without a word.
export PATH="$CLANGARM64:$PATH"
PYTHON="${PYTHON:-}"

root_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root_dir"
[ -n "$SWITCH_PGO_DIR" ] || SWITCH_PGO_DIR="$root_dir/pgo-deko3d"

DXC_X64="$root_dir/tools/XenosRecomp/thirdparty/dxc-bin/bin/x64"

log() { echo; echo "==== $* ===="; }

# ---------------------------------------------------------------- preconditions
for f in default.xex default.xexp shader.ar; do
  [ -f "UnleashedRecompLib/private/$f" ] || { echo "Missing UnleashedRecompLib/private/$f (copy from your game dump)." >&2; exit 2; }
done
[ -x "$CMAKE" ] || { echo "cmake not found at $CMAKE (install MSYS2 clangarm64 cmake)." >&2; exit 2; }
[ -x "$CLANG64/clang.exe" ] || { echo "clang64 not found at $CLANG64 (pacman -S mingw-w64-clang-x86_64-clang)." >&2; exit 2; }
for candidate in "$PYTHON" python3 python; do
  [ -n "$candidate" ] && "$candidate" -c 'import compression.zstd' 2>/dev/null && { PYTHON="$candidate"; break; }
  PYTHON=""
done
[ -n "$PYTHON" ] || { echo "Python 3.14 or later is required (set PYTHON)." >&2; exit 2; }

# ------------------------------------------------------------- 1. apply patches
log "1/7 apply submodule patches"
apply_patch() { # $1 submodule dir, $2... patch files applied in order after one reset
  local dir="$1"; shift
  local stamp="$root_dir/build/patch-stamps/$(echo "$dir" | tr '/' '_').stamp"
  ( cd "$dir" 2>/dev/null || exit 0
    # When the submodule holds exactly what these patches produced last time, its files are left
    # alone: rewriting them gave them new timestamps, which rebuilt the host tools on every build.
    local patches_id diff_id
    patches_id="$(for name in "$@"; do cat "$root_dir/patches/$name" 2>/dev/null; done | sha256sum | cut -c1-64)"
    diff_id="$(git diff | sha256sum | cut -c1-64)"
    if [ -f "$stamp" ] && [ "$(sed -n 1p "$stamp")" = "$patches_id" ] && [ "$(sed -n 2p "$stamp")" = "$diff_id" ]; then
      echo "  $dir: patches already applied"
      exit 0
    fi
    git checkout -- . 2>/dev/null
    for name in "$@"; do
      local p="$root_dir/patches/$name"
      [ -f "$p" ] || continue
      if   git apply --check "$p" 2>/dev/null; then git apply "$p"; echo "  applied $name"
      elif git apply --ignore-whitespace "$p" 2>/dev/null; then echo "  applied $name (ws)"
      else echo "  WARNING: $name did not apply cleanly" >&2; fi
    done
    mkdir -p "$(dirname "$stamp")"
    { echo "$patches_id"; git diff | sha256sum | cut -c1-64; } > "$stamp" )
}
apply_patch thirdparty/imgui              imgui.patch
apply_patch thirdparty/implot             implot.patch
apply_patch thirdparty/concurrentqueue    concurrentqueue.patch
apply_patch tools/XenonRecomp             XenonRecomp.patch
apply_patch tools/XenosRecomp             XenosRecomp-mingw-dxc.patch XenosRecomp-switch-perf.patch XenosRecomp-deko3d.patch

# --------------------------------------------------- 2. host tools (arm64, native)
log "2/7 build host tools (arm64)"
CC="$CLANGARM64/clang.exe" CXX="$CLANGARM64/clang++.exe" \
"$CMAKE" -S . -B build/host-tools -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DUNLEASHED_RECOMP_HOST_TOOLS_ONLY=ON -DCMAKE_INTERPROCEDURAL_OPTIMIZATION=OFF \
  -DCMAKE_CXX_FLAGS="-include cstdlib -include cstdio" -DCMAKE_MAKE_PROGRAM="$NINJA"
"$CMAKE" --build build/host-tools -j"$JOBS" --target XenonRecomp file_to_c x_decompress

# ---------------- 3. shader tools (x86_64: XenosRecomp for the x64 DXC, SPIRV-Cross, uam)
log "3/7 build the shader tools (x64)"
PATH="$CLANG64:$DXC_X64:$PATH" CC="$CLANG64/clang.exe" CXX="$CLANG64/clang++.exe" \
"$CMAKE" -S . -B build/host-tools-x64 -G Ninja \
  -DCMAKE_SYSTEM_NAME=Windows -DCMAKE_SYSTEM_PROCESSOR=AMD64 \
  -DCMAKE_BUILD_TYPE=Release -DUNLEASHED_RECOMP_HOST_TOOLS_ONLY=ON \
  -DCMAKE_INTERPROCEDURAL_OPTIMIZATION=OFF \
  -DCMAKE_CXX_FLAGS="-include cstdlib -include cstdio" -DCMAKE_MAKE_PROGRAM="$NINJA"
"$CMAKE" --build build/host-tools-x64 -j"$JOBS" --target XenosRecomp
CLANG64="$CLANG64" CMAKE="$CMAKE" NINJA="$NINJA" JOBS="$JOBS" bash tools/deko3d/build_tools.sh

# ------------------------------------------------------- 4. recompile PPC from XEX
log "4/7 recompile PPC from default.xex (+ default.xexp title update)"
# ppc/ belongs to the recompiler that wrote it (its patch), to its mode and to the TOML (functions, mid-asm
# hooks): regenerate when any of them changes. CMake never regenerates ppc/ (UnleashedRecompLib/CMakeLists.txt).
codegen_stamp="UnleashedRecompLib/ppc/codegen.txt"
codegen_id="$(cat patches/XenonRecomp.patch tools/switch-codegen-pass.py UnleashedRecompLib/config/SWA.toml 2>/dev/null | sha256sum | cut -c1-64) classic=$SWITCH_CLASSIC_CODEGEN $SWITCH_CODEGEN_PASS"
if [ -f UnleashedRecompLib/ppc/ppc_recomp.0.cpp ] && [ "$(cat "$codegen_stamp" 2>/dev/null)" != "$codegen_id" ]; then
  echo "  ppc/ was generated by another recompiler or mode; regenerating"
  # Only the generated files: the folder keeps its tracked .gitignore.
  find UnleashedRecompLib/ppc -maxdepth 1 -type f ! -name .gitignore -delete
fi
if [ ! -f UnleashedRecompLib/ppc/ppc_recomp.0.cpp ]; then
  mkdir -p UnleashedRecompLib/ppc # XenonRecomp does not create it
  XENON_RECOMP_CLASSIC="$SWITCH_CLASSIC_CODEGEN" XENON_RECOMP_FEWER_MODE_SWITCHES="$SWITCH_FEWER_MODE_SWITCHES" \
  XENON_RECOMP_EXPLICIT_FMA="$SWITCH_EXPLICIT_FMA" XENON_RECOMP_SCALAR_RSQRT="$SWITCH_SCALAR_RSQRT" \
  build/host-tools/tools/XenonRecomp/XenonRecomp/XenonRecomp.exe \
    UnleashedRecompLib/config/SWA.toml tools/XenonRecomp/XenonUtils/ppc_context.h
  [ -f UnleashedRecompLib/ppc/ppc_recomp.0.cpp ] || { echo "XenonRecomp wrote no code to UnleashedRecompLib/ppc" >&2; exit 1; }
  # Round 11 code generation options, on XenonRecomp's own output (it refuses a second run on the same ppc/).
  "$PYTHON" tools/switch-codegen-pass.py || exit 1
  echo "$codegen_id" > "$codegen_stamp"
else echo "  ppc/ already generated (delete UnleashedRecompLib/ppc to regenerate)"; fi

if [ "$SWITCH_DIRECT_CALLS" = "1" ]; then
  # Idempotent: undoes its previous run first, so new hooks are picked up. The classic A/B build keeps
  # every definition a plain one (no .text.hot section).
  SWITCH_HOT_FUNCTIONS="$([ "$SWITCH_CLASSIC_CODEGEN" = "1" ] && echo 0 || echo 1)" \
  "$PYTHON" tools/switch-direct-calls.py
else
  [ -f UnleashedRecompLib/ppc/direct_calls.txt ] && "$PYTHON" tools/switch-direct-calls.py --undo
fi

# Round 15: the copies of recompiled functions with their registers in locals (the audio kernels, the main-thread
# clusters) are made from this build's recompiled code, so each copy is the code of the function it replaces.
"$PYTHON" tools/switch-localize.py || exit 1

# No function that the port replaces may be called past its replacement (a list made before the replacement was written).
for code in UnleashedRecompLib/ppc UnleashedRecompLib/ppc_rules; do
  [ -f "$code/direct_calls.txt" ] || continue
  "$PYTHON" tools/base-codegen/port_hooks.py --direct-calls "$code" || exit 1
done

# --------------------------------------------------------- 5. generate shaders
log "5/7 generate the game's and the app's shaders"
XD="build/host-tools/tools/x_decompress/x_decompress.exe"
XS="build/host-tools-x64/tools/XenosRecomp/XenosRecomp/XenosRecomp.exe"
SPIRV_CROSS="build/deko3d-tools/spirv-cross/spirv-cross.exe"
UAM="build/deko3d-tools/uam/uam.exe"
shader_dir="UnleashedRecompLib/shader"
shader_stamp="$shader_dir/deko3d_shaders.made_by"
# The files hold compiled shaders, so ones made by an older translator or compiler look valid. Track the inputs.
shader_id="$(cat patches/XenosRecomp-*.patch tools/XenosRecomp/XenosRecomp/shader_common.h tools/deko3d/*.py "$UAM" "$SPIRV_CROSS" | sha256sum | cut -c1-64)"
if [ -f "$shader_dir/shader_cache_deko3d.cpp" ] && [ "$(cat "$shader_stamp" 2>/dev/null)" = "$shader_id" ]; then
  echo "  the game's shaders are up to date"
else
  rm -f "$shader_stamp"
  [ -f UnleashedRecompLib/private/shader_decompressed.ar ] || "$XD" UnleashedRecompLib/private/shader.ar UnleashedRecompLib/private/shader_decompressed.ar
  # Shaders compiled by the former compiler must not be taken for this one's.
  rm -rf build/deko3d_variants
  PATH="$CLANG64:$DXC_X64:$PATH" "$PYTHON" tools/deko3d/game_shaders.py --xenos-recomp "$XS" --spirv-cross "$SPIRV_CROSS" --uam "$UAM" --jobs "$JOBS"
  echo "$shader_id" > "$shader_stamp"
fi
"$PYTHON" tools/deko3d/app_shaders.py --spirv-cross "$SPIRV_CROSS" --uam "$UAM"

# ------------------------------------------------- 6. configure + build the app
log "6/7 configure + cross-compile the Switch app"
export DEVKITPRO
PATH="$DEVKITPRO/devkitA64/bin:$PATH" \
"$CMAKE" -S . -B build/switch-app -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=toolchains/switch-devkitA64.cmake -DCMAKE_BUILD_TYPE=Release \
  -DDEVKITPRO="$DEVKITPRO" \
  -DZSTD_BUILD_SHARED=OFF -DZSTD_BUILD_PROGRAMS=OFF \
  -DUNLEASHED_RECOMP_SWITCH=ON \
  -DUNLEASHED_RECOMP_HOST_TOOLS_DIR="$root_dir/build/host-tools" \
  -DUNLEASHED_RECOMP_HOST_FILE_TO_C="$root_dir/build/host-tools/tools/file_to_c/file_to_c.exe" \
  -DUNLEASHED_RECOMP_HOST_X_DECOMPRESS="$root_dir/build/host-tools/tools/x_decompress/x_decompress.exe" \
  -DUNLEASHED_RECOMP_HOST_XENON_RECOMP="$root_dir/build/host-tools/tools/XenonRecomp/XenonRecomp/XenonRecomp.exe" \
  -DUNLEASHED_RECOMP_SWITCH_LTO="$([ "$SWITCH_LTO" = "1" ] && echo ON || echo OFF)" \
  -DUNLEASHED_RECOMP_SWITCH_LTO_JOBS="$SWITCH_LTO_JOBS" \
  -DUNLEASHED_RECOMP_SWITCH_PGO="$SWITCH_PGO" \
  -DUNLEASHED_RECOMP_SWITCH_PGO_DIR="$SWITCH_PGO_DIR" \
  -DUNLEASHED_RECOMP_SWITCH_RECOMP_O2="$([ "$SWITCH_RECOMP_O2" = "1" ] && echo ON || echo OFF)" \
  -DUNLEASHED_RECOMP_SWITCH_O2="$([ "$SWITCH_O2" = "1" ] && echo ON || echo OFF)" \
  -DUNLEASHED_RECOMP_SWITCH_IPA_PTA="$([ "$SWITCH_IPA_PTA" = "1" ] && echo ON || echo OFF)" \
  -DUNLEASHED_RECOMP_SWITCH_EXPLICIT_FMA="$([ "$SWITCH_EXPLICIT_FMA" = "1" ] && echo ON || echo OFF)" \
  -DUNLEASHED_RECOMP_SWITCH_CLASSIC_CODEGEN="$([ "$SWITCH_CLASSIC_CODEGEN" = "1" ] && echo ON || echo OFF)" \
  -DUNLEASHED_RECOMP_SWITCH_BUILD_ID="$SWITCH_BUILD_ID" \
  -DCMAKE_MAKE_PROGRAM="$NINJA"
# SWITCH_FIRST_TARGETS="obj1 obj2...": build these ninja targets (e.g. object files of hand-edited sources) first, so
# that their compile errors show up before the long compile of the recompiled code.
if [ -n "${SWITCH_FIRST_TARGETS:-}" ]; then
  PATH="$DEVKITPRO/devkitA64/bin:$PATH" "$CMAKE" --build build/switch-app -j"$JOBS" --target $SWITCH_FIRST_TARGETS
fi
PATH="$DEVKITPRO/devkitA64/bin:$PATH" "$CMAKE" --build build/switch-app -j"$JOBS" --target UnleashedRecomp

if [ "$SWITCH_DIRECT_CALLS" = "1" ]; then
  # Every sub_X in the ELF that is not an alias of its __imp__sub_X body is a hook; none of them may have
  # been called directly.
  "$PYTHON" tools/switch-direct-calls.py --verify-elf build/switch-app/UnleashedRecomp/UnleashedRecomp \
    --nm "$DEVKITPRO/devkitA64/bin/aarch64-none-elf-nm"
fi

# ------------------------------------------------------------------ 7. package
log "7/7 package NRO"
DEVKITPRO="$DEVKITPRO" bash tools/package-switch-nro.sh

echo; echo "==== Switch build complete: dist/switch/UnleashedRecomp.nro ===="
