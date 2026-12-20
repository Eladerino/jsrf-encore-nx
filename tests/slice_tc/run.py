"""Run the real guest-lock slice check with a time-critical holder.

Cuts two pieces of src/kernel/kernel_bridge.c verbatim: the slice state and
counters (g_slice_owner to the per-thread statistics) and
xbox_guest_lock_yield_now, and builds them with tests/slice_tc/test_main.c,
which stands in for the clock, the lock itself and the thread priority, so
each case can say exactly how long the holder has run and whether anyone is
queued. Runs it twice: with RECOMP_SLICE_TC_MS unset (the 50 ms default) and
with RECOMP_SLICE_TC_MS=0 (hand over at the slice, as before). The guest
lock's real mutex and the hand-over wait's timing are not exercised here.
POSIX only; requires GCC on PATH.
"""
import os
import pathlib
import subprocess
import sys
import tempfile

if os.name == "nt":
    print("slice_tc: skipped, POSIX only")
    sys.exit(0)

root = pathlib.Path(__file__).resolve().parents[2]
bridge = (root / "src/kernel/kernel_bridge.c").read_text(encoding="utf-8")


def cut(text, start, end):
    return text[text.index(start):text.index(end, text.index(start))]


state = cut(bridge, "static unsigned long g_slice_owner;",
            "/* Per-thread queueing statistics")
yield_now = cut(bridge, "void xbox_guest_lock_yield_now(void)\n{",
                "/* Run a device's interrupt handler on this thread")

prelude = """
#include "kernel.h"
#include "xbox_memory_layout.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* What the cut reads from the rest of kernel_bridge.c. */
int32_t g_xbox_guest_cpu_preempt;
static RECOMP_TLS int t_guest_holds;
static RECOMP_TLS long long t_guest_since;
static RECOMP_TLS int t_in_callback;
void xbox_guest_lock_release(void);
void xbox_guest_lock_acquire(void);
"""

with tempfile.TemporaryDirectory(prefix="slice_tc-") as directory:
    src = pathlib.Path(directory) / "slice_cut.c"
    src.write_text(prelude + state + yield_now
                   + (root / "tests/slice_tc/test_main.c").read_text(encoding="utf-8"),
                   encoding="utf-8")
    exe = str(pathlib.Path(directory) / "test")
    inc = [f"-I{root / d}" for d in ("include", "src", "src/kernel", "src/platform")]
    subprocess.run(["gcc", "-std=gnu11", "-O2", "-w", *inc, str(src), "-o", exe],
                   check=True)
    rc = 0
    for cap in (None, "0"):
        env = dict(os.environ)
        env.pop("RECOMP_SLICE_TC_MS", None)
        for var in ("RECOMP_SLICE_MS", "RECOMP_SLICE_RAISED_MS",
                    "RECOMP_SLICE_FROM_RETAKE", "RECOMP_HANDOFF_US"):
            env.pop(var, None)
        if cap is not None:
            env["RECOMP_SLICE_TC_MS"] = cap
        run = subprocess.run([exe], capture_output=True, text=True,
                             timeout=60, env=env)
        print(run.stdout, end="")
        rc |= run.returncode
    sys.exit(rc)
