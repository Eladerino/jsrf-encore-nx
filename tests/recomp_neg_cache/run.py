#!/usr/bin/env python3
"""Build and run the recomp_neg_cache host test: the negative cache
behind recomp_lookup_manual (hit/miss/collision contract)."""
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
OUT = os.path.join(HERE, "test_negcache")


def main():
    cmd = [
        "cc", "-std=c11", "-D_POSIX_C_SOURCE=200809L", "-O1", "-Wall", "-Wextra",
        "-I", os.path.join(ROOT, "port"),
        os.path.join(HERE, "test_main.c"),
        "-o", OUT,
    ]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        print(r.stdout)
        print(r.stderr)
        return 1
    r = subprocess.run([OUT], capture_output=True, text=True)
    print(r.stdout, end="")
    print(r.stderr, end="", file=sys.stderr)
    return r.returncode


if __name__ == "__main__":
    sys.exit(main())
