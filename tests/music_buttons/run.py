"""Compile the Black/White button state machine
(port/music_buttons.h) and drive it without the game.

edge: a press is the step where the level rises, once. hold:
holding the button does not repeat. gate: while the gate is
shut nothing fires, and a button held across the gate opening
is not a press (its level was already tracked). both: the two
buttons decide independently on the same step.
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
    "edge": ["edge: a press fires once, on the rise"],
    "hold": ["hold: holding does not repeat"],
    "gate": ["gate: shut gate, no fire; held across, no press"],
    "both": ["both: the two buttons decide independently"],
}

with tempfile.TemporaryDirectory(prefix="music_buttons-") as directory:
    exe = str(pathlib.Path(directory) / "test.exe")
    subprocess.run(cc + ["-std=c11", "-Wall", "-Wextra", "-Iport",
                         "tests/music_buttons/test_main.c", "-o", exe],
                   cwd=root, check=True)
    for name, logs in cases.items():
        run = subprocess.run([exe, name], capture_output=True, text=True, timeout=10)
        if run.returncode != 0:
            raise SystemExit(f"{name}: exit {run.returncode}\n{run.stdout}{run.stderr}")
        for line in logs:
            if line not in run.stdout:
                raise SystemExit(f"{name}: no '{line}' in the output:\n{run.stdout}")
        print(run.stdout.strip())
print("music_buttons: all", len(cases), "cases pass")
