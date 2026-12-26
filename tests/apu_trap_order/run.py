"""The 0.7.0 Garage freeze's order of events against src/apu/apu_trap_order.h.

test_main.c replays it on a model of the processor's voice lists, DirectSound's
copy of them and its idle-voice handler: voice 5 at the top ends, the
processor traps with its idle report, the game starts a sound before the
handler runs, the handler takes 5 out, the trap clears. With methods running
as they arrive (the fix), the processor's list agrees with DirectSound's copy.
Run again with RECOMP_APU_QUEUE_TRAPPED=1 (methods held through the trap, as
in 0.7.0), the same replay must leave the list looping at voice 5, the shape
in the freeze log. Also checks that src/apu/apu_vp.c asks apu_method_waits.
POSIX only; requires GCC on PATH.
"""
import os
import pathlib
import subprocess
import sys
import tempfile

if os.name == "nt":
    print("apu_trap_order: skipped, POSIX only")
    sys.exit(0)

root = pathlib.Path(__file__).resolve().parents[2]
vp = (root / "src/apu/apu_vp.c").read_text(encoding="utf-8")
if "apu_method_waits(" not in vp or '#include "apu_trap_order.h"' not in vp:
    print("apu_trap_order: FAIL src/apu/apu_vp.c does not ask apu_method_waits")
    sys.exit(1)

with tempfile.TemporaryDirectory(prefix="apu_trap_order-") as directory:
    exe = str(pathlib.Path(directory) / "test")
    subprocess.run(["gcc", "-std=gnu11", "-O2", "-Wall", f"-I{root / 'src/apu'}",
                    str(root / "tests/apu_trap_order/test_main.c"), "-o", exe], check=True)
    rc = 0
    for queue in (None, "1"):
        env = dict(os.environ)
        env.pop("RECOMP_APU_QUEUE_TRAPPED", None)
        if queue:
            env["RECOMP_APU_QUEUE_TRAPPED"] = queue
        run = subprocess.run([exe], capture_output=True, text=True, timeout=60, env=env)
        print(run.stdout, end="")
        rc |= run.returncode
    sys.exit(rc)
