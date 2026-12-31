"""The see-through fix's decisions (src/nv2a_dk/dk_seethru.h), driven
without the renderer: a depth-writing see-through draw splits, and
every keep-whole rule holds on its own.
Requires GCC on PATH. CC, when set, is the compiler instead of gcc.
"""
import os
import pathlib
import shlex
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))
with tempfile.TemporaryDirectory(prefix="seethru-") as d:
    exe = f"{d}/test"
    subprocess.run(cc + ["-std=c11", "-Wall", "-Wextra", "-Isrc/nv2a_dk",
                         "tests/seethru/test_main.c", "-o", exe],
                   cwd=root, check=True)
    subprocess.run([exe], cwd=root, check=True, timeout=30)
