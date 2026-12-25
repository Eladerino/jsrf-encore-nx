"""Compile D8's pure FOV scale maths (port/fov_scale.h) and drive
it without the game.

scale: exactly 1.0 at the stock 75 (no float drift), the
tan-half-angle ratios at 60, 90 and 100, monotone over the row's
whole 60..100 range, clamped outside it. apply: the camera
device's tan and angle scaled by those ratios, and at 75 both
come back exactly as they went in -- the stock projection, bit
for bit. Requires GCC on PATH. CC, when set, is the compiler.
"""
import os
import pathlib
import shlex
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))

cases = {
    "scale": ["scale: exactly 1 at 75, tan ratios at 60/90/100, monotone, clamped"],
    "apply": ["apply: identity at 75 exactly, tan and angle follow the row"],
}

with tempfile.TemporaryDirectory(prefix="fov-") as directory:
    exe = str(pathlib.Path(directory) / "test.exe")
    subprocess.run(cc + ["-std=c11", "-Wall", "-Wextra", "-Iport",
                         "tests/fov/test_main.c", "-o", exe, "-lm"],
                   cwd=root, check=True)
    for name, logs in cases.items():
        run = subprocess.run([exe, name], capture_output=True, text=True, timeout=10)
        if run.returncode != 0:
            raise SystemExit(f"{name}: exit {run.returncode}\n{run.stdout}{run.stderr}")
        for line in logs:
            if line not in run.stdout:
                raise SystemExit(f"{name}: no '{line}' in the output:\n{run.stdout}")
        print(run.stdout.strip())
print("fov: all", len(cases), "cases pass")
