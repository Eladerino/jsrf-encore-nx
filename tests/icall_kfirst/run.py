"""Drive recomp_icall_resolve with and without icall_kfirst.

Cuts recomp_icall_resolve and its icall_kfirst switch from
port/recomp_manual.c verbatim and builds them against stand-in lookups
(test_main.c) that count their calls. Run twice, with RECOMP_ICALL_KFIRST=1
and unset: both must resolve every address to the same function, cache only
generated-table results, and let a VA at 0xFE000000 or above that is not a
thunk fall through to the old order. With the switch on, a thunk VA must
reach the kernel lookup without touching the other three. Requires GCC on
PATH.
"""
import os
import pathlib
import subprocess
import sys
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
src = (root / "port/recomp_manual.c").read_text(encoding="utf-8")
start = src.index("#define ICALL_KERNEL_VA_MIN")
end = src.index("/* ---- end recomp_icall_resolve ---- */")
here = pathlib.Path(__file__).resolve().parent
source = ("#include <stdint.h>\n#include <stdlib.h>\n"
          "typedef void (*recomp_func_t)(void);\n"
          "recomp_func_t recomp_lookup_manual(uint32_t);\n"
          "recomp_func_t recomp_lookup(uint32_t);\n"
          "recomp_func_t recomp_lookup_kernel(uint32_t);\n"
          + src[start:end] + "\n"
          + (here / "test_main.c").read_text(encoding="utf-8"))

ok = True
with tempfile.TemporaryDirectory(prefix="icall-kfirst-") as d:
    exe = str(pathlib.Path(d) / "t")
    subprocess.run(["gcc", "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror",
                    "-x", "c", "-", "-o", exe], input=source, text=True, check=True)
    for on in ("1", None):
        env = {k: v for k, v in os.environ.items() if k != "RECOMP_ICALL_KFIRST"}
        if on:
            env["RECOMP_ICALL_KFIRST"] = on
        r = subprocess.run([exe, "on" if on else "off"], env=env,
                           capture_output=True, text=True, timeout=60)
        print(r.stdout + r.stderr, end="")
        ok = ok and r.returncode == 0
print("icall_kfirst: all passed" if ok else "icall_kfirst: FAILED")
sys.exit(0 if ok else 1)
