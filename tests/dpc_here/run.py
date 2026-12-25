"""The 0.2.37 Garage freeze's lock order, driven on the real DPC code.

Cuts three pieces of src/kernel/kernel_bridge.c verbatim: the DPC queue
(KeInsertQueueDpc and the take under the guest lock), the deferred-routine
runner with its DISPATCH_LEVEL raise, and both drains (the timer thread's
and kernel_drain_dpcs_here, the one after an interrupt a thread takes on
itself). tests/dpc_here/test_main.c stands in for guest memory, the guest
lock, IRQL and DirectSound: a "waiter" holds DirectSound's critical section
and waits for a voice to retire, its interrupt handler queues the DPC that
retires it, and the DPC asks DirectSound's lock helper for the section,
which on the console it only takes at PASSIVE_LEVEL.

Runs three ways: as shipped (both on), RECOMP_DPC_HERE=0 (the DPC waits for
the timer thread, as in 0.2.37) and RECOMP_DPC_HERE=0 RECOMP_DPC_IRQL=0
(the timer thread's DPC at PASSIVE_LEVEL, which waits on the waiter for
ever). POSIX only; requires GCC on PATH.
"""
import os
import pathlib
import subprocess
import sys
import tempfile

if os.name == "nt":
    print("dpc_here: skipped, POSIX only")
    sys.exit(0)

root = pathlib.Path(__file__).resolve().parents[2]
bridge = (root / "src/kernel/kernel_bridge.c").read_text(encoding="utf-8")


def cut(text, start, end):
    return text[text.index(start):text.index(end, text.index(start))]


runner = cut(bridge, "/* A deferred routine runs at DISPATCH_LEVEL.",
             "/* -- KeSynchronizeExecution")
queue = cut(bridge, "#define XBOX_MAX_PENDING_DPC",
            "/* Call a connected interrupt service routine.")
drain = cut(bridge, "static void kernel_drain_dpcs(void)\n{",
            "/* ── KeInitializeDpc")
here = cut(bridge, "static unsigned long g_dpc_here_runs;",
           "/* Take the APU's interrupt on this thread")

prelude = (root / "tests/dpc_here/prelude.h").read_text(encoding="utf-8")

with tempfile.TemporaryDirectory(prefix="dpc_here-") as directory:
    src = pathlib.Path(directory) / "dpc_cut.c"
    src.write_text(prelude + runner + queue + drain + here
                   + (root / "tests/dpc_here/test_main.c").read_text(encoding="utf-8"),
                   encoding="utf-8")
    exe = str(pathlib.Path(directory) / "test")
    inc = [f"-I{root / d}" for d in ("include", "src", "src/kernel", "src/platform")]
    subprocess.run(["gcc", "-std=gnu11", "-O2", "-w", *inc, str(src), "-o", exe],
                   check=True)
    rc = 0
    for here_on, irql_on in ((None, None), ("0", None), ("0", "0")):
        env = dict(os.environ)
        env.pop("RECOMP_DPC_HERE", None)
        env.pop("RECOMP_DPC_IRQL", None)
        if here_on is not None:
            env["RECOMP_DPC_HERE"] = here_on
        if irql_on is not None:
            env["RECOMP_DPC_IRQL"] = irql_on
        run = subprocess.run([exe], capture_output=True, text=True,
                             timeout=60, env=env)
        print(run.stdout, end="")
        if run.returncode:
            print(run.stderr, end="")
        rc |= run.returncode
    sys.exit(rc)
