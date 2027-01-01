"""The guest lock and the kernel dispatcher's lock lines, cut out of
src/kernel/kernel_bridge.c verbatim, with stand-ins for what they read from
the rest of it. Shared by tests/adx_turn and tests/adx_music."""
import pathlib
import subprocess

root = pathlib.Path(__file__).resolve().parents[2]
bridge = (root / "src/kernel/kernel_bridge.c").read_text(encoding="utf-8")


def cut(start, end):
    at = bridge.index(start)
    return bridge[at:bridge.index(end, at)]


macros = "\n".join(line for line in bridge.splitlines()
                   if line.startswith(("#define BRIDGE_MEM32(", "#define XBOX_TO_NATIVE(",
                                       "#define STACK_ARG(")))
worker = cut("static void bridge_run_thread_inline(", "static DWORD WINAPI bridge_thread_main(")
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
RECOMP_TLS uint32_t g_xbox_kernel_caller, g_seh_ebp;
typedef void (*recomp_func_t)(void);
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


def build(directory, main, *more, defines=()):
    """Compile the cuts, `main` appended, and the real sources; the program's path."""
    directory = pathlib.Path(directory)
    src = directory / "bridge_cut.c"
    src.write_text(prelude + macros + "\n" + worker + lock + dispatch
                   + main.read_text(encoding="utf-8"), encoding="utf-8")
    exe = str(directory / "test")
    inc = [f"-I{root / d}" for d in ("include", "src", "src/kernel", "src/platform", "port")]
    subprocess.run(["gcc", "-std=gnu11", "-O2", "-w", "-pthread", *defines, *inc,
                    f"-I{directory}", str(src),
                    str(root / "src/kernel/kernel_rtl.c"),
                    str(root / "src/kernel/kernel_thread.c"),
                    str(root / "src/platform/win32_compat.c"),
                    str(root / "src/platform/encore_env.c"),
                    *map(str, more), "-o", exe, "-lm"], check=True)
    return exe
