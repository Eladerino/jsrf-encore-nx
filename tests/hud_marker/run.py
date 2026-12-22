"""Compile the Deck kit (src/nv2a_dk/dk_hudkit.c) and drive its graffiti
counter marker without the game.

marker_load: a made-up model (a plain ring with two loose triangles in
it, and the same ring as a strip) goes through the reader, validates
and draws in place of the fallback ring.
marker_broken: models with no triangles, too many triangles, a
non-finite vertex or an outline that is not round all fall back, and
the tile still draws.
marker_guest: the guest walk reads the made-up model out of a fake
guest memory in the game's own mesh layout; a bad address falls back.
marker_colours: the tile's bar fills yellow, and the count turns
yellow, not cyan, when every tag is done.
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
    "marker_load": ["marker_load:"],
    "marker_broken": ["marker_broken:"],
    "marker_guest": ["marker_guest:"],
    "marker_colours": ["marker_colours:"],
}

with tempfile.TemporaryDirectory(prefix="hud_marker-") as directory:
    exe = str(pathlib.Path(directory) / "test.exe")
    subprocess.run(cc + ["-std=c11", "-Wall", "-Wextra", "-Isrc/nv2a_dk",
                         "src/nv2a_dk/dk_hudkit.c",
                         "tests/hud_marker/test_main.c", "-o", exe, "-lm"],
                   cwd=root, check=True)
    for name, logs in cases.items():
        run = subprocess.run([exe, name], capture_output=True, text=True, timeout=10)
        if run.returncode != 0:
            raise SystemExit(f"{name}: exit {run.returncode}\n{run.stdout}{run.stderr}")
        for line in logs:
            if line not in run.stdout:
                raise SystemExit(f"{name}: no '{line}' in the output:\n{run.stdout}")
        print(run.stdout.strip())
print("hud_marker: all", len(cases), "cases pass")
