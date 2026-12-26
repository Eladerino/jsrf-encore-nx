#!/bin/bash
#
# Stop a build whose generated code has no loop back-edge checks.
#
#   tools/regen/check_back_edge.sh <generated code folder>
#
# tools.recomp writes a RECOMP_BACK_EDGE call at every loop's back edge only
# when it is run with --back-edge-yield. Those calls are where a guest thread
# spinning in a loop gives up the guest lock and takes a waiting interrupt.
# Without them every such loop holds the lock until it ends on its own, and a
# loop that waits on another thread never does: 0.7.0 test 241 was generated
# without the flag (0 calls, against 6,614 in 240) and froze at Load Game, with
# no time slice handed over in the whole run (Sheet rows 1327, 1332, 1334).
#
# Exits 1, with the fix in words, when the folder's generated C holds none.
# JSRF_ALLOW_NO_BACK_EDGE=1 lets such a build through on purpose.
set -euo pipefail
GEN="${1:?the generated code folder}"
n=$( { cat "$GEN"/recomp_0*.c 2>/dev/null || true; } | { grep -o 'RECOMP_BACK_EDGE' || true; } | wc -l | tr -d ' ')
if [ "${n:-0}" -gt 0 ]; then
    echo "back-edge checks: $n in $GEN"
    exit 0
fi
if [ "${JSRF_ALLOW_NO_BACK_EDGE:-0}" = "1" ]; then
    echo "back-edge checks: none in $GEN, let through (JSRF_ALLOW_NO_BACK_EDGE=1)" >&2
    exit 0
fi
cat >&2 <<MSG
STOP: the generated code in $GEN has no RECOMP_BACK_EDGE calls.
It was generated without --back-edge-yield, and a build from it can freeze
for good in any guest loop that waits on another thread (0.7.0 test 241).
Regenerate with tools.recomp ... --back-edge-yield --exclude-manual
port/recomp_manual.c, then the chain passes 1-3 (tools/regen/README.md).
JSRF_ALLOW_NO_BACK_EDGE=1 builds it anyway.
MSG
exit 1
