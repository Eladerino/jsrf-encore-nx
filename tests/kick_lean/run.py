"""Run D3D's KickOff handshake on host threads, with and without kick_lean.

Cuts the kick signal, the pushbuffer thread's wait, the flush-ack thread
and xbox_nv2a_kick/hurry from src/kernel/xbox_memory_layout.c verbatim
(the POSIX half), and drives them from tests/kick_lean/test_main.c with a
game thread doing 20,000 KickOffs against a pushbuffer thread and the
flush-ack thread. Every flush bit must clear, the pushbuffer thread must be
kicked, and RECOMP_KICK_LEAN=1 must skip signals that would wake nobody
(and only then). The per-KickOff time printed is this host's, not the
Switch's. POSIX only; requires GCC on PATH.
"""
import os
import pathlib
import subprocess
import sys
import tempfile

if os.name == "nt":
    print("kick_lean: skipped, POSIX only")
    sys.exit(0)

root = pathlib.Path(__file__).resolve().parents[2]
src = (root / "src/kernel/xbox_memory_layout.c").read_text(encoding="utf-8")


def cut(start, end):
    a = src.index(start)
    return src[a:src.index(end, a)]


handshake = cut("static pthread_mutex_t s_kick_mu = PTHREAD_MUTEX_INITIALIZER;",
                "/* Executor load counters for the renderer's [perf] report")
kick = cut("void xbox_nv2a_kick(void)\n{", "#else\nvoid xbox_nv2a_kick(void) { }")
prelude = """#define _GNU_SOURCE
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
#include "platform/encore_env.h"   /* the cut flush-ack code reads through the overlay (Review 3) */
typedef void *LPVOID; typedef unsigned long DWORD;
#define WINAPI
static volatile long g_nv2a_ack_stop;
static long InterlockedCompareExchange(volatile long *p, long x, long c)
{ __atomic_compare_exchange_n(p, &c, x, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); return c; }
static int s_flush_ack = -1;
static int s_kick_on = -1;
static volatile int s_hurry;
static volatile uint32_t s_kicks;
"""
source = (prelude + handshake + kick
          + (root / "tests/kick_lean/test_main.c").read_text(encoding="utf-8"))

with tempfile.TemporaryDirectory(prefix="kick_lean-") as directory:
    exe = str(pathlib.Path(directory) / "test")
    subprocess.run(["gcc", "-std=gnu11", "-O2", "-Wall", "-Wno-unused-function",
                    "-pthread", "-Isrc", "-x", "c", "-", "src/platform/encore_env.c", "-o", exe],
                   input=source, text=True, check=True)
    rc = 0
    for lean in ("1", None):
        env = dict(os.environ)
        env.pop("RECOMP_KICK_LEAN", None)
        if lean:
            env["RECOMP_KICK_LEAN"] = lean
        run = subprocess.run([exe], capture_output=True, text=True, timeout=300, env=env)
        print(run.stdout + run.stderr, end="")
        rc |= run.returncode
    sys.exit(rc)
