#!/usr/bin/env bash
# The game's code from the renut ultimate base's generator, with the base's whole chain of code rules and its machine copies of the functions in
# UnleashedRecompLib/config/machine_copies.txt, into UnleashedRecompLib/ppc_base/ (docs/SWITCH-DEKO3D.md, "The base's generator").
#
#   tools/base-codegen/generate.sh <checkout of the base> <work folder> <default_patched.xex>
#
# UnleashedRecompLib/ppc/ has to be there (tools/build-switch.sh, steps 1 to 4). Then:  BASE_CODE=1 RECONFIGURE=1 tools/deko3d/build.sh
#   REXGLUE   the base's generator (default <base>/out/host/rexglue.exe)
#   PYTHON    default python
#   JOBS      worker processes of the last rule batch, about 1 GB each (default 4)
#   KEEP      1: the work folder's tools and settings stay as they are (only the code is made again)
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -W 2>/dev/null || pwd)"; root="$(cd "$here/../.." && pwd -W 2>/dev/null || pwd)"
base=$1 work=$2 xex=$3
: "${PYTHON:=python}" "${REXGLUE:=$base/out/host/rexglue.exe}" "${JOBS:=4}" "${KEEP:=0}"
[ "$KEEP" = 1 ] || "$PYTHON" "$here/make_tree.py" "$base" "$xex" "$work"
rm -rf "$work/app/generated"; mkdir -p "$work/app/generated" "$work/out"
(cd "$work/app" && REXGLUE_DUMP_IMAGE="$work/out/renut_image.bin" "$REXGLUE" codegen --ignore-stamp renut_manifest.toml > "$work/codegen.log" 2>&1) ||
  { tail -5 "$work/codegen.log"; exit 1; }
# What the port's own generator settings leave out and the base's keep (skipCalleeSaves): the stores of the registers a function saves.
(cd "$work" && "$PYTHON" "$here/drop_saves.py" --gen app/generated)
# The chain, unchanged. Without its steps for store cards and the reset guard: the base's renderer reads those marks, this port's has no use for them.
# No marks for calls that a census of the running game would name either (RENUT_TRUSTED_CALLS_TEXT: this game has none, and the base has them off).
(cd "$work" && PYTHONUTF8=1 RENUT_POST_CODEGEN_STRICT=1 RENUT_CARD_ORDER=0 RENUT_RESET_GUARD=0 RENUT_TRUSTED_CALLS_TEXT=0 RENUT_CODEGEN_BATCH9_JOBS="$JOBS" \
  "$PYTHON" tools/post_codegen.py > "$work/post.log" 2>&1) || { tail -15 "$work/post.log"; exit 1; }
grep -A12 'bulk: .* left out' "$work/post.log" || true
out="$root/UnleashedRecompLib/ppc_base"
"$PYTHON" "$here/bridge.py" "$root/UnleashedRecompLib/ppc" "$root/tools/XenonRecomp/XenonUtils/ppc_context.h" "$work/app/generated" "$work/app/generated"
"$PYTHON" "$here/expte_range.py" "$work/app/generated"
"$PYTHON" "$here/take.py" "$work/app/generated" "$out"
