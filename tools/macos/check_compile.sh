#!/bin/bash
#
# Compile the Mac engine and launcher with no game files, as far as that goes:
# the game's own code is left out, so the engine compiles in full and its link
# must be short of that code and nothing else. Runs in the host tests on a Mac
# (.github/workflows/host-tests.yml). The result cannot be run.
#
set -euo pipefail
cd "$(dirname "$0")/../.."
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

gen="$work/gen/recomp/gen"
mkdir -p "$gen"
cp templates/runtime/*.h "$gen/"
echo '#include "recomp_types.h"' > "$gen/recomp_0000.c"

cmake -S port -B "$work/build" -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_OSX_DEPLOYMENT_TARGET=12.0 -DJSRF_GEN_DIR="$gen"
if cmake --build "$work/build" -j"$(sysctl -n hw.ncpu)" -- -k > "$work/log" 2>&1; then
    echo "the engine linked without the game's code, which this check does not expect"
    exit 1
fi
if grep -E '(fatal )?error:' "$work/log" | grep -vE 'linker command failed|symbol\(s\) not found'; then
    echo "FAIL: the engine does not compile for the Mac"
    exit 1
fi
# ld lists each missing symbol as  "_name", referenced from:
grep -oE '"_[A-Za-z0-9_]+", referenced from' "$work/log" | cut -d'"' -f2 | sort -u > "$work/missing"
[ -s "$work/missing" ] || { tail -n 40 "$work/log"; echo "FAIL: no link was reached"; exit 1; }
if grep -vE '^_(sub_[0-9A-F]{8}(_gen)?|recomp_lookup|recomp_dispatch_init|xbe_entry_point)$' "$work/missing"; then
    echo "FAIL: the names above are defined nowhere in a Mac build"
    exit 1
fi
echo "engine: compiles, and lacks only the game's own $(wc -l < "$work/missing" | tr -d ' ') functions"

printf '#!/bin/bash\necho 0.0.0\n' > "$work/jsrf_recomp"
chmod +x "$work/jsrf_recomp"
bash launcher/build_app.sh "$work/jsrf_recomp" "$work"
codesign --verify --deep --strict "$work/JSRF Encore.app"
[ -f "$work/JSRF Encore.app/Contents/Resources/AppIcon.icns" ] || { echo "FAIL: no icon"; exit 1; }
echo "launcher: compiles and packs"
