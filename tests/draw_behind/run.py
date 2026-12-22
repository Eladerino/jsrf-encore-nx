"""Hand CActMan::draw to another host thread, in every draw_behind mode.

Builds the real port/draw_behind.c, the two wrappers it hooks cut verbatim
from port/recomp_manual.c (sub_00013930, the draw, and sub_001912A0,
KickOff), and tests/draw_behind/test_main.c, which stands in for the
generated draw body and the runtime around it: the thread-local guest
registers, a fake guest memory with a guest stack and TIB, a guest lock
with kernel_bridge.c's semantics (an exempt thread never takes it) and a
thread that waits for that lock, as the timer thread does.

Runs it with RECOMP_DRAW_BEHIND unset (0), 1, 2 and 3. Each run compares
every pass against the same passes with the stand-in called directly:
mode 0 and every waited-for draw must leave the registers, the x87 and
SIMD state and the caller's stack exactly as the direct call does; mode 2
must return with esp, ebx/esi/edi, the x87 depth and the control words of
the direct call and the scratch registers of the draw before, overlap the
draws it does not wait for with the engine's own work, never have two
draws in flight, and the draw must see the registers, arguments, frame and
SEH head as they were at hand-off after the engine has overwritten them.
A KickOff from the engine during a draw must wait until the draw returns.
Mode 1 also runs one draw past the 500 ms watchdog, which must say so.

POSIX only (pthreads); requires GCC on PATH. Times are this host's.
"""
import os
import pathlib
import subprocess
import sys
import tempfile

if os.name == "nt":
    print("draw_behind: skipped, POSIX only")
    sys.exit(0)

root = pathlib.Path(__file__).resolve().parents[2]
manual = (root / "port/recomp_manual.c").read_text(encoding="utf-8")


def cut(text, start, end):
    a = text.index(start)
    return text[a:text.index(end, a)]


wrappers = ("""#include <stdint.h>
#include <stdlib.h>
#include <time.h>
extern void xbox_nv2a_kick(void);
extern void xbox_nv2a_hurry(int on);
extern void sub_001912A0_gen(void);
"""
            + cut(manual, "/* RECOMP_KICK_TIME=1 (options.txt", "\n/* ---- sub_00194210")
            + cut(manual, "extern void sub_00013930_gen(void);", "\n/* ---- sub_00013A80"))

inc = [f"-I{root / d}" for d in ("include", "src", "src/kernel", "src/platform")]
with tempfile.TemporaryDirectory(prefix="draw_behind-") as directory:
    d = pathlib.Path(directory)
    (d / "wrappers.c").write_text(wrappers, encoding="utf-8")
    exe = str(d / "test")
    subprocess.run(["gcc", "-std=gnu11", "-O2", "-Wall", "-Wextra", "-pthread", *inc,
                    str(root / "port/draw_behind.c"), str(d / "wrappers.c"),
                    str(root / "tests/draw_behind/test_main.c"), "-o", exe, "-lm"],
                   check=True)
    rc = 0
    for mode in (None, "1", "2", "3"):
        env = dict(os.environ)
        env.pop("RECOMP_DRAW_BEHIND", None)
        if mode:
            env["RECOMP_DRAW_BEHIND"] = mode
        run = subprocess.run([exe], capture_output=True, text=True, timeout=120, env=env)
        print(run.stdout, end="")
        if mode == "1" and "[DRAWB] WATCHDOG" not in run.stderr:
            print("  FAIL: the 700 ms draw raised no watchdog line")
            rc |= 1
        if run.returncode:
            print(run.stderr, end="")
        rc |= run.returncode
    sys.exit(rc)
