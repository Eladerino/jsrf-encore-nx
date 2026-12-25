"""Compile the Deck kit (src/nv2a_dk/dk_hudkit.c) and drive its graffiti
counter marker without the game.

marker_load: a made-up model (a plain ring with two loose triangles in
it, and the same ring as a strip) goes through the reader, validates
and draws in place of the fallback ring.
marker_broken: models with no triangles, too many triangles, a
non-finite vertex or an outline that is not round all fall back, and
the tile still draws.
marker_guest: the guest walk reads the made-up model out of a fake
guest memory in the game's own node-tree layout; a bad address falls
back.
marker_tree: a child node with its own matrix and a stride that is
not 0x18 lands its centre triangles inside the ring.
marker_refused: a read refused partway through the model leaves the
fallback, not a partial model, and the next load is clean.
marker_point: the node block at +0x20 is a point, not a matrix (the
0.2.34 phone log read it as a matrix and got extents 0); a ten-triangle
card falls back with its real extents and a reason that names a picture.
marker_box: two boxes of 12 triangles, 1.10 by 1.00 by 1.10, like the
real items in 0.2.35's [MARKER] lines, fall back to the tile's own ring
(0.2.35 accepted them as round and drew a square); a ring with a little
depth still loads.
marker_picture: a made-up picture (a ring round a bar, from numbers) in
seven encodings (A8R8G8B8 swizzled, A4R4G4B4 linear, A1R5G5B5, DXT1
punch-through, DXT5, and two opaque ones read by luminance) all become
the same marker, matching the picture on at least 98% of its sure texels;
a 128-texel one is cut to the 48-cell grid.
marker_picture_bad: odd sizes, volume textures, unknown formats, empty
masks and refused reads fall back to the tile's own ring.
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
    "marker_tree": ["marker_tree:"],
    "marker_point": ["marker_point:"],
    "marker_box": ["marker_box:"],
    "marker_picture": ["marker_picture:"],
    "marker_picture_bad": ["marker_picture_bad:"],
    "marker_refused": ["marker_refused:"],
    "marker_loop_index": ["marker_loop_index:"],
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
