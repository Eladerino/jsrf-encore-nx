#!/usr/bin/env python3
"""Build and run the regs_block host test: RECOMP_REGS_BLOCK mode --
the block definition from xbox_memory_layout.c, a generated-style TU,
and the reset values on the main thread and a new pthread.

Also guards the drift between the suite's expected reset values and
the initializer xbox_memory_layout.c actually carries: if the shipped
values change, this suite's expectations must change with them, loudly.
"""
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))

EXPECTED_INIT = [
    ".fs_base = XBOX_TIB_MAIN",
    ".eflags = 0x00000202u",
    ".fp_control_word = 0x037Fu",
    ".fp_cc = 0x4000",
    ".mxcsr = 0x1F80u",
]


def main():
    layout = os.path.join(ROOT, "src", "kernel", "xbox_memory_layout.c")
    text = open(layout).read()
    m = re.search(r"g_recomp_regs = \{(.*?)\};", text, re.S)
    if not m:
        print("regs_block: g_recomp_regs initializer not found in xbox_memory_layout.c")
        return 1
    for want in EXPECTED_INIT:
        if want not in m.group(1):
            print(f"regs_block: initializer drift: {want!r} not in xbox_memory_layout.c")
            return 1

    # The binary is built in a temp dir, not beside the sources
    # (Review 3, 947350d): the in-tree build was committed once by
    # accident, and an untracked one still dirties the tree for the
    # next reader. The pattern is tests/cs_starve/run.py's.
    with tempfile.TemporaryDirectory(prefix="regs_block-") as directory:
        out = os.path.join(directory, "test_regs_block")
        cmd = [
            "cc", "-std=c11", "-D_POSIX_C_SOURCE=200809L", "-D_DEFAULT_SOURCE",
            "-O1", "-Wall", "-Wextra",
            "-DRECOMP_REGS_BLOCK=1",
            "-ffunction-sections", "-fdata-sections",
            "-I", os.path.join(ROOT, "src", "kernel"),
            "-I", os.path.join(ROOT, "src"),
            "-I", os.path.join(ROOT, "templates", "runtime"),
            "-I", os.path.join(ROOT, "port"),
            "-I", os.path.join(ROOT, "include"),
            os.path.join(HERE, "test_main.c"),
            os.path.join(HERE, "gen_style.c"),
            os.path.join(ROOT, "src", "kernel", "xbox_memory_layout.c"),
            "-Wl,--gc-sections", "-lpthread",
            "-o", out,
        ]
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode != 0:
            print(r.stdout)
            print(r.stderr)
            return 1
        r = subprocess.run([out], capture_output=True, text=True)
        print(r.stdout, end="")
        print(r.stderr, end="", file=sys.stderr)
        return r.returncode


if __name__ == "__main__":
    sys.exit(main())
