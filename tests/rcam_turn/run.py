"""Compile the right-stick camera made on the game's own camera
(port/rcam_turn.c) and drive it without the game, one case to a run.

turn: a positive turn turns the view right (in the game's left-handed
world), keeps the eye's height and distance, and moves the game's heading
by the turn, frame after frame, with nothing drifting. tilt: looking up
lowers the eye about the target at the same distance and facing, within
its elevation limits, never forcing an eye the game put below them, and
no tilt straight overhead. pull_in: an open line leaves the eye, a wall
brings it in to half a unit short, and a wall nearer than two units leaves
no room. hold: Tracking's heading held from a turn's start while the left
stick stays held, ended by letting go or the L trigger. tether: a model of
a smoothed follow camera, turned a frame at a time: a second at full stick
turns 2.6 radians, it stays where it was put, and skating swings it in
behind the skater. stay: STAYS PUT's direction, held from the first turn.
trail: BACK AS YOU SKATE for a turn of the picture, against a rope's own
path. close: CAMERA FEEL: CLOSE.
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

# case: log lines it must print
cases = {
    "turn": ["turn: right is right, the heading follows, nothing drifts"],
    "tilt": ["tilt: up lowers the eye, within its limits"],
    "pull_in": ["pull_in: in front of the wall, or no room"],
    "hold": ["hold: from a turn's start, while the left stick stays held"],
    "tether": ["tether: turned 2.600 in a second, stays, swings behind when skating"],
    "stay": ["stay: held from the first turn on, the short way round"],
    "trail": ["trail: as a tether does, by the distance skated"],
    "close": ["close: nearer and lower, the same way round"],
}

with tempfile.TemporaryDirectory(prefix="rcam_turn-") as directory:
    exe = str(pathlib.Path(directory) / "test.exe")
    subprocess.run(cc + ["-std=c11", "-Wall", "-Wextra", "-Iport", "port/rcam_turn.c",
                         "tests/rcam_turn/test_main.c", "-o", exe, "-lm"],
                   cwd=root, check=True)
    for name, logs in cases.items():
        run = subprocess.run([exe, name], capture_output=True, text=True, timeout=10)
        if run.returncode != 0:
            raise SystemExit(f"{name}: exit {run.returncode}\n{run.stdout}{run.stderr}")
        for line in logs:
            if line not in run.stderr:
                raise SystemExit(f"{name}: no '{line}' in the log:\n{run.stderr}")

print("rcam_turn: all", len(cases), "cases pass")
