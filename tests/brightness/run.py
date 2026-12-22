"""Compile D4's pure curve and ramp maths (port/brightness.h) and
drive it without the game.

curve: identity at 1.00 exactly, monotone, endpoints held. ramp:
the identity ramp recognised, a real ramp applied per colour with
the curve composing after it. pass: skipped entirely at 1.00 with
an identity ramp. Requires GCC on PATH. CC, when set, is the
compiler.
"""
import os
import pathlib
import shlex
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))

cases = {
    "curve": ["curve: identity at 1.00, monotone, endpoints held, middle moves"],
    "ramp": ["ramp: identity recognised, table applied per colour, curve composes"],
    "pass": ["pass: skipped at 1.00 with the identity ramp; steps 0.70..1.50"],
}

with tempfile.TemporaryDirectory(prefix="brightness-") as directory:
    exe = str(pathlib.Path(directory) / "test.exe")
    subprocess.run(cc + ["-std=c11", "-Wall", "-Wextra", "-Iport",
                         "tests/brightness/test_main.c", "-o", exe, "-lm"],
                   cwd=root, check=True)
    for name, logs in cases.items():
        run = subprocess.run([exe, name], capture_output=True, text=True, timeout=10)
        if run.returncode != 0:
            raise SystemExit(f"{name}: exit {run.returncode}\n{run.stdout}{run.stderr}")
        for line in logs:
            if line not in run.stdout:
                raise SystemExit(f"{name}: no '{line}' in the output:\n{run.stdout}")
        print(run.stdout.strip())
print("brightness: all", len(cases), "cases pass")
