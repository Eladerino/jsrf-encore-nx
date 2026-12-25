"""Compile D9's HRIR tap decode (port/hrir_decode.h) and drive it
without the game.

all: every one of the 256 byte values against the hardware format
computed independently in the test (sign bit 7, exponent bits
4-6, mantissa bits 0-3, magnitude (e ? (16+m) << (e-1) : m) /
2048). spots: the pinned values, including the largest tap and
the byte the old plain-signed decode read worst. Requires GCC on
PATH. CC, when set, is the compiler.
"""
import os
import pathlib
import shlex
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))

cases = {
    "all": ["all: every one of the 256 bytes matches the format"],
    "spots": ["spots: zero, subnormals, the largest tap, the old decode's worst byte"],
}

with tempfile.TemporaryDirectory(prefix="hrir_decode-") as directory:
    exe = str(pathlib.Path(directory) / "test.exe")
    subprocess.run(cc + ["-std=c11", "-Wall", "-Wextra", "-Iport",
                         "tests/hrir_decode/test_main.c", "-o", exe, "-lm"],
                   cwd=root, check=True)
    for name, logs in cases.items():
        run = subprocess.run([exe, name], capture_output=True, text=True, timeout=10)
        if run.returncode != 0:
            raise SystemExit(f"{name}: exit {run.returncode}\n{run.stdout}{run.stderr}")
        for line in logs:
            if line not in run.stdout:
                raise SystemExit(f"{name}: no '{line}' in the output:\n{run.stdout}")
        print(run.stdout.strip())
print("hrir_decode: all", len(cases), "cases pass")
