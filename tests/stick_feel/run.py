"""Compile D2's pure shaping (port/stick_feel.h) and drive it
without the game.

sweep: a sweep table over stick positions -- the dead zone's edge
starts at the game's first live value, the rim reaches exactly
1.0, the output is smooth along every ray. nosnap: no axis
snapping -- shallow and diagonal pushes near the centre keep both
axes alive, where the stock per-axis zeroing kills the small one.
original: ORIGINAL STICK reproduces the stock output exactly.
guest: the dead zone property the wrap hands the game. cam: the
camera stick speed and inverts. bootread: the saved ORIGINAL
STICK key resolves before the boot write (row 967 fix 4). rawcam:
the right stick noted before shaping is the pad's own, the
camera's feed (row 967 fix 4). Requires GCC on PATH. CC, when
set, is the compiler.
"""
import os
import pathlib
import shlex
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))

cases = {
    "sweep": ["sweep: edge at the first live value, rim at 1.0, smooth along every ray"],
    "nosnap": ["nosnap: shallow and diagonal pushes keep both axes, in proportion"],
    "original": ["original: pass-through exact, stock output reproduced exactly"],
    "guest": ["guest: property 0 shaped, 2500 under ORIGINAL, stock threshold 8191"],
    "cam": ["cam: 100% unchanged, speed scales and clamps, inverts flip their axis"],
    "bootread": ["bootread: saved ORIGINAL STICK resolves before the boot write, variable over file"],
    "rawcam": ["rawcam: the camera's raw right stick is the pad's own, shaping kept for the game; a silent poll reads zero"],
}

with tempfile.TemporaryDirectory(prefix="stick_feel-") as directory:
    exe = str(pathlib.Path(directory) / "test.exe")
    subprocess.run(cc + ["-std=c11", "-Wall", "-Wextra", "-Iport",
                         "tests/stick_feel/test_main.c", "-o", exe, "-lm"],
                   cwd=root, check=True)
    for name, logs in cases.items():
        run = subprocess.run([exe, name], capture_output=True, text=True, timeout=10)
        if run.returncode != 0:
            raise SystemExit(f"{name}: exit {run.returncode}\n{run.stdout}{run.stderr}")
        for line in logs:
            if line not in run.stdout:
                raise SystemExit(f"{name}: no '{line}' in the output:\n{run.stdout}")
        print(run.stdout.strip())
print("stick_feel: all", len(cases), "cases pass")
