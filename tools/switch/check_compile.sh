#!/usr/bin/env bash
#
# Compile the Switch engine with no game files, as far as that goes: the
# game's own code is left out, so the engine compiles in full and its link
# must be short of that code and nothing else. Runs in the host tests, in
# devkitPro's own container (.github/workflows/host-tests.yml). It makes no
# .nro.
#
set -euo pipefail
cd "$(dirname "$0")/../.."
: "${DEVKITPRO:=/opt/devkitpro}"
export DEVKITPRO
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

gen="$work/gen/recomp/gen"
mkdir -p "$gen"
cp templates/runtime/*.h "$gen/"
echo '#include "recomp_types.h"' > "$gen/recomp_0000.c"

# The options tools/switch/build.sh builds with. Unused sections are kept, or
# the linker would drop whatever only the game's code calls, and never say
# that something it needs is missing.
cmake -S port -B "$work/build" \
      -DCMAKE_TOOLCHAIN_FILE="$DEVKITPRO/cmake/Switch.cmake" \
      -DCMAKE_BUILD_TYPE=Release -DXBOXRECOMP_DEKO3D=ON \
      -DJSRF_GEN_OPT=-O2 -DJSRF_GUEST_REGS=ON -DJSRF_GEN_DIR="$gen" \
      -DCMAKE_EXE_LINKER_FLAGS_RELEASE=-Wl,--no-gc-sections
if cmake --build "$work/build" -j"$(nproc)" -- -k > "$work/log" 2>&1; then
    echo "the engine linked without the game's code, which this check does not expect"
    exit 1
fi
if grep -E '(fatal )?error:' "$work/log" | grep -v 'ld returned'; then
    echo "FAIL: the engine does not compile for the Switch"
    exit 1
fi
grep -oE 'undefined reference to `[^'"'"']+' "$work/log" | cut -d'`' -f2 | sort -u > "$work/missing"
[ -s "$work/missing" ] || { tail -n 40 "$work/log"; echo "FAIL: no link was reached"; exit 1; }
# nir_ and spirv_ are Mesa's own unused parts, __gcov_ the profiling build's.
if grep -vE '^(nir_.*|spirv_to_nir|__gcov_(dump|reset)|sub_[0-9A-F]{8}(_gen)?|recomp_lookup|recomp_dispatch_init|xbe_entry_point)$' "$work/missing"; then
    echo "FAIL: the names above are defined nowhere in a Switch build"
    exit 1
fi
echo "engine: compiles, and lacks only the game's own $(grep -vcE '^(nir_|spirv_|__gcov_)' "$work/missing") functions"
