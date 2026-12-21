"""Compile the DXT edge fix and its checks, and run them, without the game.

Builds src/nv2a_dk/dk_dxtfix.c (plain C, no deko3d) with
src/nv2a_dk/test_dxtfix.c under AddressSanitizer and UBSan where the
compiler has them: the alpha must be exactly BC1's, opaque texels keep
their colour, and transparent texels beside art take a colour near it
instead of black. Requires GCC on PATH.
"""
import pathlib
import subprocess
import sys
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
sources = [str(root / "src/nv2a_dk/test_dxtfix.c"), str(root / "src/nv2a_dk/dk_dxtfix.c")]
base = ["gcc", "-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-I", str(root / "src/nv2a_dk")]
sanitize = ["-fsanitize=address,undefined", "-fno-sanitize-recover=undefined"]

with tempfile.TemporaryDirectory(prefix="dxt_edges-") as directory:
    exe = str(pathlib.Path(directory) / "test.exe")
    built = subprocess.run(base + sanitize + sources + ["-lm", "-o", exe], cwd=root)
    if built.returncode != 0:
        # A compiler without the sanitizer runtimes still runs the checks.
        subprocess.run(base + sources + ["-lm", "-o", exe], cwd=root, check=True)
    run = subprocess.run([exe], capture_output=True, text=True, timeout=120)
    print(run.stdout + run.stderr, end="")
    if run.returncode != 0:
        sys.exit(f"dxt_edges: exit {run.returncode}")
    print("dxt_edges: all checks pass")
