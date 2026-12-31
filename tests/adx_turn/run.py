"""The music library's turn against the real guest lock, on real threads.

Cuts out of src/kernel/kernel_bridge.c, verbatim: the guest lock (take, give,
slice end, drop and retake), the turn's witness, and the lines of the kernel
dispatcher that decide whether a call lets the lock go. Builds them with the
real critical sections, thread priorities and platform layer
(src/kernel/kernel_rtl.c, kernel_thread.c, src/platform/win32_compat.c).

test_main.c then runs a music thread, just above normal priority, that sets
the turn's flag, enters critical sections and burns time, against a game
thread that takes the guest lock whenever it can. It counts what it sees for
itself: the game's thread running with the flag set. With the rules on that
is never, but when the turn really has to wait; with RECOMP_ADX_TURN_KEEP=0,
as before, it happens, and the witness line says so.
POSIX only; requires GCC on PATH.
"""
import os
import pathlib
import subprocess
import sys
import tempfile

if os.name == "nt":
    print("adx_turn: skipped, POSIX only")
    sys.exit(0)

root = pathlib.Path(__file__).resolve().parents[2]
bridge = (root / "src/kernel/kernel_bridge.c").read_text(encoding="utf-8")


def cut(start, end):
    at = bridge.index(start)
    return bridge[at:bridge.index(end, at)]


macros = "\n".join(line for line in bridge.splitlines()
                   if line.startswith(("#define BRIDGE_MEM32(", "#define XBOX_TO_NATIVE(",
                                       "#define STACK_ARG(")))
lock = (cut("static unsigned long g_slice_owner;",
            "/*\n * Who is holding the thing everyone else is waiting for.")
        + cut("void xbox_guest_lock_release(void)\n{",
              "/* Stand back for a moment inside a guest spin")
        + cut("void xbox_guest_lock_yield_now(void)\n{",
              "/* Run a device's interrupt handler on this thread")
        + cut("int xbox_guest_lock_drop(void)\n{", "void xbox_guest_lock_mark_idle(void)")
        + cut("static int tc_keeps_lock(ULONG ordinal)", "/* ---- what each guest thread is doing")
        + cut("/* This thread's last kernel call, and whether",
              "static void kthread_note_wait("))
call = cut("        if (blocks && (ordinal == 224", "        if (wl) {\n            if (waitlog_is_wait")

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

ptrdiff_t g_xbox_mem_offset;
uint32_t g_xbox_code_lo, g_xbox_code_hi;
RECOMP_TLS uint32_t g_esp, g_eax;
RECOMP_TLS uint32_t g_xbox_kernel_caller;
void xbox_log(int level, const char *subsystem, const char *fmt, ...)
{ (void)level; (void)subsystem; (void)fmt; }
unsigned char xbox_KeCurrentIrql(void) { return 0; }
unsigned long xbox_kernel_tid(void) { return 1; }

/* What the cuts read from the rest of kernel_bridge.c. */
static CRITICAL_SECTION g_guest_lock;
static volatile unsigned long g_lock_owner;
static volatile long long g_lock_since;
static volatile uint32_t g_lock_owner_edge;
static unsigned long g_qpc_calls, g_qpf_calls;
int32_t g_xbox_guest_cpu_preempt;
static RECOMP_TLS int t_guest_exempt, t_in_callback;
typedef struct { volatile uint32_t ordinal, caller; volatile long long left_ms; } KThreadState;
static RECOMP_TLS KThreadState *t_kthread;
void xbox_guest_lock_acquire(void);
void xbox_guest_lock_release(void);
int xbox_guest_lock_drop(void);
void xbox_guest_lock_retake(int held);
static int bridge_thread_is_self(uint32_t tok) { return tok == 0xFFFFFFFEu; }
static int cs_lean(void) { return 0; }
"""
dispatch = """
/* The dispatcher, down to the lines cut from it. */
static void dispatch(ULONG ordinal, void (*bridge)(void))
{
    int blocks = kernel_call_blocks(ordinal);
    t_kthread->ordinal = (uint32_t)ordinal;
    t_kthread->left_ms = 0;
""" + call + """
    t_kthread->left_ms = (long long)GetTickCount64();
}
"""

with tempfile.TemporaryDirectory(prefix="adx_turn-") as directory:
    src = pathlib.Path(directory) / "bridge_cut.c"
    src.write_text(prelude + macros + "\n" + lock + dispatch
                   + (root / "tests/adx_turn/test_main.c").read_text(encoding="utf-8"),
                   encoding="utf-8")
    exe = str(pathlib.Path(directory) / "test")
    inc = [f"-I{root / d}" for d in ("include", "src", "src/kernel", "src/platform", "port")]
    subprocess.run(["gcc", "-std=gnu11", "-O2", "-w", "-pthread", *inc, str(src),
                    str(root / "src/kernel/kernel_rtl.c"),
                    str(root / "src/kernel/kernel_thread.c"),
                    str(root / "src/platform/win32_compat.c"),
                    str(root / "src/platform/encore_env.c"),
                    "-o", exe, "-lm"], check=True)
    rc = 0
    for keep in ("1", "0"):
        env = {k: v for k, v in os.environ.items() if not k.startswith("RECOMP_")}
        env.update(RECOMP_ADX_TURN_KEEP=keep, RECOMP_LOCK_IDLE="1")
        run = subprocess.run([exe], capture_output=True, text=True, timeout=120, env=env)
        print(run.stdout, end="")
        said = "ran in the middle of the music thread's turn" in run.stderr
        if said != (keep == "0"):
            print("  FAIL the witness line", "was" if said else "was not", "printed")
            rc = 1
        if run.returncode:
            print(run.stderr)
            rc = 1
    sys.exit(rc)
