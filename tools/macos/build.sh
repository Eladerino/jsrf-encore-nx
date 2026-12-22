#!/bin/bash
#
# Build "JSRF Encore.app" on a Mac, from your own copy of the game.
#
#   tools/macos/build.sh /path/to/game.iso
#   tools/macos/build.sh /path/to/game-folder      (the one with default.xbe)
#
# Everything it makes stays in this folder: the Python tools in .venv, the
# translated game in port/recomp/gen, the app in dist-mac. It installs nothing
# on the Mac itself and never changes the game's files. docs/mac.md has the
# steps in plain words.
#
#   SKIP_RECOMP=1   reuse the translated game from the last run (after a git
#                   pull that did not change tools/ or port/recomp_manual.c)
#   JOBS=n          how many files to compile at once (default: every core)
#
# Written for the bash 3.2 that macOS ships.
set -euo pipefail

repo="$(cd "$(dirname "$0")/../.." && pwd)"
log="$repo/build-mac.log"
say() { printf '\n== %s\n' "$*"; }
die() { printf '\nStopped: %s\n' "$*" >&2; exit 1; }

[ $# -eq 1 ] || die "give it your game: $0 /path/to/game.iso (or the folder with default.xbe)"
input="$1"
[ -e "$input" ] || die "there is nothing at $input"
input="$(cd "$(dirname "$input")" && pwd)/$(basename "$input")"
cd "$repo"

# ---------------------------------------------------------------- the Mac
say "Checking this Mac"
[ "$(uname -s)" = Darwin ] || die "this script is for a Mac"
# Asked of the hardware: a terminal running under Rosetta says x86_64.
[ "$(sysctl -n hw.optional.arm64 2>/dev/null || echo 0)" = 1 ] ||
    die "this Mac has an Intel chip, and the game needs Apple Silicon (M1 or later)"
[ "$(sw_vers -productVersion | cut -d. -f1)" -ge 12 ] || die "macOS 12 or later is needed"
if ! xcode-select -p >/dev/null 2>&1 || ! xcrun --find swiftc >/dev/null 2>&1; then
    die "Apple's command line tools are missing. Run this, let it finish, then start again:
    xcode-select --install"
fi

# Apple's own python3 is 3.9 and the tools need 3.10, so look past it.
python=""
for p in python3.14 python3.13 python3.12 python3.11 python3.10 python3 \
         /opt/homebrew/bin/python3 /usr/local/bin/python3 \
         /Library/Frameworks/Python.framework/Versions/Current/bin/python3; do
    if "$p" -c 'import sys; sys.exit(sys.version_info < (3, 10))' >/dev/null 2>&1; then
        python="$p"; break
    fi
done
[ -n "$python" ] || die "Python 3.10 or later is needed. Install it from https://www.python.org/downloads/ and start again"
echo "macOS $(sw_vers -productVersion), $("$python" --version)"

free="$(df -g "$repo" | awk 'NR==2 {print $4}')"
[ "$free" -ge 10 ] || echo "Only $free GB free on this disk. If the build stops for lack of space, that is why."

# ---------------------------------------------------------------- the tools
say "Python tools, in .venv"
[ -x .venv/bin/python3 ] || "$python" -m venv .venv
.venv/bin/python3 -m pip install --quiet --disable-pip-version-check capstone
PATH="$repo/.venv/bin:$PATH"
command -v cmake >/dev/null 2>&1 ||
    .venv/bin/python3 -m pip install --quiet --disable-pip-version-check cmake
hash -r
cmake --version | head -n 1

# ---------------------------------------------------------------- the game
say "Checking your game"
mkdir -p game_files
rm -f game_files/default.xbe
if [ -d "$input" ]; then
    [ -f "$input/default.xbe" ] || die "that folder has no default.xbe in it"
    cp "$input/default.xbe" game_files/default.xbe
else
    python3 -m tools.xiso get "$input" default.xbe -o game_files/ ||
        die "that file is not an Xbox disc image the tools can read"
fi
# The engine's own check, built on its own first: the wrong disc is worth
# knowing about before the long part, not after it.
check="$(mktemp -d)"
trap 'rm -rf "$check"' EXIT
cat > "$check/main.c" <<'C'
#include <stdio.h>
#include "xbe_check.h"
int main(int argc, char **argv)
{
    char why[1024] = "";
    int r = argc == 2 ? jsrf_xbe_check_folder(argv[1], why, sizeof why) : JSRF_XBE_MISSING;
    if (r != JSRF_XBE_OK) puts(why);
    return r;
}
C
cc -Iport -Iport/ios -o "$check/xbe" "$check/main.c" port/xbe_check.c port/ios/xiso.c
"$check/xbe" game_files || die "the game needs the standalone US disc of Jet Set Radio Future"
echo "It is the standalone US disc."

# ---------------------------------------------------------------- translate
if [ "${SKIP_RECOMP:-0}" = 1 ] && [ -f port/recomp/gen/recomp_dispatch.c ]; then
    say "Reusing the translated game (SKIP_RECOMP=1)"
    # The generated code carries its own copy of this header.
    cmp -s templates/runtime/recomp_types.h port/recomp/gen/recomp_types.h ||
        cp templates/runtime/recomp_types.h port/recomp/gen/recomp_types.h
else
    say "Translating the game to C (details in build-mac.log)"
    : > "$log"
    run() {
        python3 -m "$@" >> "$log" 2>&1 || { tail -n 15 "$log" >&2; die "$1 failed. The whole log is $log"; }
    }
    run tools.xbe_parser game_files/default.xbe --json game_files/default_analysis.json
    run tools.disasm game_files/default.xbe
    run tools.func_id game_files/default.xbe
    run tools.abi_analysis game_files/default.xbe
    run tools.recomp game_files/default.xbe --all --split 1000 --back-edge-yield \
        --exclude-manual port/recomp_manual.c --gen-dir port/recomp/gen
    grep -E '[0-9]+/[0-9]+ functions \(0 failed\)' "$log" | tail -n 1 | grep . ||
        die "some of the game did not translate. The whole log is $log"
fi

# ---------------------------------------------------------------- build
say "Building the game (the long part, and the Mac will get warm)"
cmake -S port -B build-mac -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_DEPLOYMENT_TARGET=12.0
cmake --build build-mac -j"${JOBS:-$(sysctl -n hw.ncpu)}"

say "Making the app"
mkdir -p dist-mac
bash launcher/build_app.sh build-mac/jsrf_recomp dist-mac
codesign --verify --deep --strict "dist-mac/JSRF Encore.app"

say "Done"
echo "The app is $repo/dist-mac/JSRF Encore.app"
echo "Drag it to Applications, open it, and choose your game when it asks."
