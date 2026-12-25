"""Compile D5's pure decisions (port/audio_gain.h) and drive them
without the game.

target: the gain matrix -- volume scales, the menu duck acts only
while the menu is open, mute and a muted background stand over
everything. ramp: the 10 ms ramp has no step larger than the ramp
slope and takes exactly its sample count for full scale. apply:
the stage seeds at the target, ramps to silence, settles at the
gain. Requires GCC on PATH. CC, when set, is the compiler.
"""
import os
import pathlib
import shlex
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))

cases = {
    "target": ["target: volume, duck only in menu, mute and background stand over"],
    "ramp": ["ramp: no step larger than the ramp slope, full scale in 10 ms"],
    "apply": ["apply: seeded at target, ramps to silence, settles at the gain"],
}

with tempfile.TemporaryDirectory(prefix="audio_gain-") as directory:
    exe = str(pathlib.Path(directory) / "test.exe")
    subprocess.run(cc + ["-std=c11", "-Wall", "-Wextra", "-Iport",
                         "tests/audio_gain/test_main.c", "-o", exe, "-lm"],
                   cwd=root, check=True)
    for name, logs in cases.items():
        run = subprocess.run([exe, name], capture_output=True, text=True, timeout=10)
        if run.returncode != 0:
            raise SystemExit(f"{name}: exit {run.returncode}\n{run.stdout}{run.stderr}")
        for line in logs:
            if line not in run.stdout:
                raise SystemExit(f"{name}: no '{line}' in the output:\n{run.stdout}")
        print(run.stdout.strip())
print("audio_gain: all", len(cases), "cases pass")
