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
or JSRF_ADX_LOCK=0 alone, it happens as before, and the witness line says so.
RECOMP_ADX_TURN_KEEP has the last word when both are set.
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

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import cuts  # noqa: E402

with tempfile.TemporaryDirectory(prefix="adx_turn-") as directory:
    exe = cuts.build(directory, cuts.root / "tests/adx_turn/test_main.c")
    rc = 0
    for keep, options in (("1", {}), ("0", {"RECOMP_ADX_TURN_KEEP": "0"}),
                          ("0", {"JSRF_ADX_LOCK": "0"}),
                          ("1", {"JSRF_ADX_LOCK": "0", "RECOMP_ADX_TURN_KEEP": "1"})):
        env = {k: v for k, v in os.environ.items() if not k.startswith(("RECOMP_", "JSRF_"))}
        env.update(options, RECOMP_LOCK_IDLE="1")
        print("adx_turn:", " ".join(f"{k}={v}" for k, v in options.items()) or "no options")
        run = subprocess.run([exe, keep], capture_output=True, text=True, timeout=120, env=env)
        print(run.stdout, end="")
        said = "ran in the middle of the music thread's turn" in run.stderr
        if said != (keep == "0"):
            print("  FAIL the witness line", "was" if said else "was not", "printed")
            rc = 1
        if run.returncode:
            print(run.stderr)
            rc = 1
    sys.exit(rc)
