"""Compile the shuffle reseed pieces (port/shuffle_seed.h) and
drive them without the game.

lcg: the step is the game's own (sub_00066950: state * 141 + 971,
masked to 15 bits), checked against hand-computed values. pick:
the stage dispatcher's model (sub_00117350: step, scale by the
set's count, truncate, clamp) stays in range for every set size
and state. seed: a clock seed is 15-bit, and a minute of
neighbouring seconds spreads the first pick. reseed: once per
new nonzero mission.
Requires GCC on PATH, including MinGW on Windows.
CC, when set, is the compiler instead of gcc.
"""
import os
import pathlib
import shlex
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))

cases = {
    "lcg": ["lcg: the game's step, exact"],
    "pick": ["pick: in range, ends and middle exact"],
    "seed": ["seed: 15-bit, neighbouring seconds spread"],
    "reseed": ["reseed: once per new nonzero mission"],
}

with tempfile.TemporaryDirectory(prefix="shuffle_seed-") as directory:
    exe = str(pathlib.Path(directory) / "test.exe")
    subprocess.run(cc + ["-std=c11", "-Wall", "-Wextra", "-Iport",
                         "tests/shuffle_seed/test_main.c", "-o", exe],
                   cwd=root, check=True)
    for name, logs in cases.items():
        run = subprocess.run([exe, name], capture_output=True, text=True, timeout=10)
        if run.returncode != 0:
            raise SystemExit(f"{name}: exit {run.returncode}\n{run.stdout}{run.stderr}")
        for line in logs:
            if line not in run.stdout:
                raise SystemExit(f"{name}: no '{line}' in the output:\n{run.stdout}")
        print(run.stdout.strip())
print("shuffle_seed: all", len(cases), "cases pass")
