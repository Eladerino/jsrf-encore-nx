"""Run the real critical-section bridges on host threads, with and without cs_lean.

Cuts the critical-section block of src/kernel/kernel_bridge.c (from the
watchdog's GCS tables to the end of bridge_RtlLeaveCriticalSection) verbatim,
with the three memory macros it uses, and builds it with the real
src/kernel/kernel_rtl.c, src/kernel/kernel_thread.c and
src/platform/win32_compat.c (no copy) and tests/cs_lean/test_main.c. Then
runs it twice: once with RECOMP_CS_LEAN=1 and once without. Both runs must
keep six threads apart on 200 sections through the bridges while the shadow
and watchdog tables fill, record and clear owners, hand a release over to a
queued waiter and not to nobody, and read a thread's priority the same both
ways. The dispatcher's half (the guest-lock drop around the take, and the
summary's clock read) is not built here. POSIX only (pthreads); requires GCC
on PATH.
"""
import os
import pathlib
import subprocess
import sys
import tempfile

if os.name == "nt":
    print("cs_lean: skipped, POSIX only")
    sys.exit(0)

root = pathlib.Path(__file__).resolve().parents[2]
bridge = (root / "src/kernel/kernel_bridge.c").read_text(encoding="utf-8")


def cut(text, start, end):
    return text[text.index(start):text.index(end, text.index(start))]


block = cut(bridge, "#define GCS_SLOTS 64",
            "/* \u2500\u2500 KeQueryPerformanceCounter")
macros = [line for line in bridge.splitlines()
          if line.startswith(("#define BRIDGE_MEM32(", "#define XBOX_TO_NATIVE(",
                              "#define STACK_ARG("))]
assert len(macros) == 3, macros

prelude = """
#include "kernel.h"
#include "xbox_memory_layout.h"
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

with tempfile.TemporaryDirectory(prefix="cs_lean-") as directory:
    src = pathlib.Path(directory) / "bridge_cut.c"
    src.write_text(prelude + "\n".join(macros) + "\n" + block + after
                   + (root / "tests/cs_lean/test_main.c").read_text(encoding="utf-8"),
                   encoding="utf-8")
    exe = str(pathlib.Path(directory) / "test")
    inc = [f"-I{root / d}" for d in ("include", "src", "src/kernel", "src/platform")]
    # -w: the files under test print DWORD with %lu, which is fine on the
    # console and warns here; the test is about locking, not printf.
    subprocess.run(["gcc", "-std=gnu11", "-O2", "-w", "-pthread", *inc, str(src),
                    str(root / "src/kernel/kernel_rtl.c"),
                    str(root / "src/kernel/kernel_thread.c"),
                    str(root / "src/platform/win32_compat.c"),
                    str(root / "src/platform/encore_env.c"),
                    "-o", exe, "-lm"], check=True)
    rc = 0
    for lean in ("1", None):
        env = dict(os.environ)
        env.pop("RECOMP_CS_LEAN", None)
        if lean:
            env["RECOMP_CS_LEAN"] = lean
        run = subprocess.run([exe], capture_output=True, text=True,
                             timeout=300, env=env)
        print(run.stdout, end="")
        rc |= run.returncode
    sys.exit(rc)
