#!/bin/bash
# Build the Windows engine for JSRF Encore (llvm-mingw, WSL).
#
#   tools/windows/build.sh [build-dir]
#
# The Encore front-end (settings menu, Deck HUD, Phone) is a CMake option,
# NV2A_GL_ENCORE_MENU. Its default is OFF everywhere except Android, so a
# fresh configure that does not name it builds a plain recomp with none of
# the Encore layer in it -- that is how the vc262 Windows build shipped
# without the menu (Dec 27, 2026). This script names it, and its mutually
# exclusive sibling, on the command line every time, so no build dir's
# cache decides the question by accident.
set -euo pipefail

repo="$(cd "$(dirname "$0")/../.." && pwd)"
build="${1:-$repo/../build-winfront-encore-win}"
say() { printf '\n== %s\n' "$*"; }

command -v cmake >/dev/null || { echo "cmake is missing" >&2; exit 1; }
command -v ninja >/dev/null || export PATH="$HOME/bin:$PATH"
command -v ninja >/dev/null || { echo "ninja is missing" >&2; exit 1; }

say "Configuring $build (Encore front-end ON, explicitly)"
cmake -S "$repo/port" -B "$build" -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$repo/launcher/windows/llvm-mingw.cmake" \
  -DCMAKE_BUILD_TYPE=Release \
  -DNV2A_GL_CONTEXT=sdl \
  -DNV2A_GL_ENCORE_MENU=ON \
  -DNV2A_GL_MENU=OFF

grep -q "NV2A_GL_ENCORE_MENU:BOOL=ON" "$build/CMakeCache.txt" || {
  echo "the configure did not take NV2A_GL_ENCORE_MENU=ON; not building" >&2; exit 1; }

say "Building jsrf_recomp"
cmake --build "$build" --target jsrf_recomp ${JOBS:+--parallel "$JOBS"}

say "Done: $build/jsrf_recomp.exe"
