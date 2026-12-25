"""Cut the DSLOOP yield wiring out of src/kernel/kernel_bridge.c and
drive it on a host (Review 3, c966f70 #7).

tests/cs_starve drives the policy header and a three-thread model on
plain mutexes; it never compiles dsloop_yield_check, so it cannot see
the wiring's guards, its arming or its mirror. This suite cuts two
blocks verbatim -- the critical-section block (the same cut
tests/cs_lean makes, so the mirror and the bridges are the real ones)
and the remedy block behind it (dsloop_yield_check itself) -- and
builds them with the real src/kernel/kernel_rtl.c,
src/kernel/kernel_thread.c and src/platform/win32_compat.c. The
wiring's far-below pieces (the guest lock's queue and take counters,
the kernel thread's identity and takes, the IRQL and callback reads,
the paired drop/retake) are test doubles defined between the cuts,
so each case sets the exact state it is about.

Cases: guards (no yield at DISPATCH_LEVEL, none inside a callback),
queue (the guest lock's queue arms it, a waiter on another section
does not), kernelwaiter (the yield stops when the only section
waiter is the kernel thread, and resumes when another joins),
recurse (a recursive hold keeps its age and its owner until the
outer leave), wins (a yield the kernel thread used is counted, and
the once-a-second summary says so).

POSIX only (pthreads); requires GCC on PATH.
"""
import os
import pathlib
import subprocess
import sys
import tempfile

if os.name == "nt":
    print("cs_starve_wiring: skipped, POSIX only")
    sys.exit(0)

root = pathlib.Path(__file__).resolve().parents[2]
bridge = (root / "src/kernel/kernel_bridge.c").read_text(encoding="utf-8")


def cut(text, start, end):
    return text[text.index(start):text.index(end, text.index(start))]


block = cut(bridge, "#define GCS_SLOTS 64",
            "/* \u2500\u2500 KeQueryPerformanceCounter")
remedy = cut(bridge, "/* \u2500\u2500 [DSLOOP] the remedy",
             "/* \u2500\u2500 KeQuerySystemTime")
macros = [line for line in bridge.splitlines()
          if line.startswith(("#define BRIDGE_MEM32(", "#define XBOX_TO_NATIVE(",
                              "#define STACK_ARG("))]
assert len(macros) == 3, macros

prelude = """
#include "kernel.h"
#include "xbox_memory_layout.h"
#include "cs_starve.h"
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* The globals the files under test read; guest memory is a plain buffer. */
ptrdiff_t g_xbox_mem_offset;
uint32_t g_xbox_code_lo, g_xbox_code_hi;
RECOMP_TLS uint32_t g_esp, g_eax;
RECOMP_TLS uint32_t g_xbox_kernel_caller;
void xbox_log(int level, const char *subsystem, const char *fmt, ...)
{ (void)level; (void)subsystem; (void)fmt; }

/* The dispatcher's per-call record, as far as these bridges read it. */
static RECOMP_TLS long long t_entered;
static uint32_t gcs_caller(void) { return 0x00012340u; }

/* The DSLOOP witness bounds its stack scan by the stack top when one is
 * known; the harness knows none, so the scan runs to its length bound. */
uint32_t xbox_current_thread_stack_top(void) { return 0; }
"""
after = """
static long long gcs_entered_ms(void) { return t_entered; }
"""
stubs = """
/* ── the wiring's far-below pieces, as test doubles ──────────────
 * Defined here, between the cuts, where the remedy block's own
 * declarations can see them. The doubles are dumb on purpose: each
 * case sets the state it is about and reads the counters back. */
static RECOMP_TLS int t_guest_exempt;
int32_t g_xbox_guest_cpu_preempt;
static unsigned char g_stub_irql;
static int g_stub_callback;
unsigned char xbox_KeCurrentIrql(void) { return g_stub_irql; }
int xbox_guest_in_callback_here(void) { return g_stub_callback; }
static unsigned long g_stub_takes, g_stub_ktakes, g_stub_kernel_tid_v;
static int g_stub_drops, g_stub_take_on_drop;
unsigned long xbox_guest_lock_takes_total(void) { return g_stub_takes; }
unsigned long xbox_kernel_lock_takes(void) { return g_stub_ktakes; }
unsigned long xbox_kernel_tid(void) { return g_stub_kernel_tid_v; }
int xbox_guest_lock_drop(void)
{
    /* A drop, and -- when the case asks for it -- the takes that land
     * while the hand-over stands back: 1 is a queued thread, 2 is the
     * kernel thread as well. */
    g_stub_drops++;
    if (g_stub_take_on_drop >= 1) g_stub_takes++;
    if (g_stub_take_on_drop >= 2) g_stub_ktakes++;
    return 1;
}
void xbox_guest_lock_retake(int held) { (void)held; }
"""

cases = {
    "guards": ["guards: no yield at DISPATCH_LEVEL or inside a callback"],
    "queue": ["queue: the guest lock's queue arms the yield, a waiter on another section does not"],
    "kernelwaiter": ["kernelwaiter: the yield stops for a kernel-only waiter and resumes when another joins",
                     "the only thread waiting"],
    "recurse": ["recurse: a recursive hold keeps its age and owner until the outer leave"],
    "wins": ["wins: a yield the kernel thread used is counted",
             "the kernel thread took the lock after 2 of them"],
}

with tempfile.TemporaryDirectory(prefix="cs_starve_wiring-") as directory:
    src = pathlib.Path(directory) / "bridge_cut.c"
    src.write_text(prelude + "\n".join(macros) + "\n" + block + after
                   + stubs
                   + remedy
                   + (root / "tests/cs_starve_wiring/test_main.c").read_text(encoding="utf-8"),
                   encoding="utf-8")
    exe = str(pathlib.Path(directory) / "test")
    inc = [f"-I{root / d}" for d in ("include", "src", "src/kernel", "src/platform")]
    # -w: the files under test print DWORD with %lu, which is fine on the
    # console and warns here; the test is about the wiring, not printf.
    subprocess.run(["gcc", "-std=gnu11", "-O2", "-w", "-pthread", *inc, str(src),
                    str(root / "src/kernel/kernel_rtl.c"),
                    str(root / "src/kernel/kernel_thread.c"),
                    str(root / "src/platform/win32_compat.c"),
                    str(root / "src/platform/encore_env.c"),  # jsrf_dbg_on (env overlay)
                    "-o", exe, "-lm"], check=True)
    for name, logs in cases.items():
        run = subprocess.run([exe, name], capture_output=True, text=True,
                             timeout=60)
        out = run.stdout + run.stderr
        if run.returncode != 0:
            raise SystemExit(f"{name}: exit {run.returncode}\n{out}")
        for line in logs:
            if line not in out:
                raise SystemExit(f"{name}: no '{line}' in the output:\n{out}")
        print(run.stdout.strip())
print("cs_starve_wiring: all", len(cases), "cases pass")
