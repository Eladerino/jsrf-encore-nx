"""The phone's MAP without the game: stage.h makes up an area in the layout of
the game's own map files, and test_main.c lays out the camera tables, the
tags, the souls and the skater in a block of guest memory. Checked: the three
small pictures and where a place in the world falls on them; files cut short
or scribbled on, under the address and undefined-behaviour checks; which file
and camera an area gets; what counts as a soul out and a spot left; and the
reading on its own thread, through areas changing under it, under the thread
checks too. The city, made up the same way: every place where it
should be, coloured by where you have been, its file cut short or scribbled on,
and read once, after the area's map and never in its way. Requires GCC on PATH. CC, when set, is the compiler instead.
"""
import os
import pathlib
import shlex
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))
kinds = [[]] if os.name == "nt" else [["-fsanitize=address,undefined", "-fno-sanitize-recover=all"], ["-fsanitize=thread"]]
with tempfile.TemporaryDirectory(prefix="phone_map-") as d:
    for i, san in enumerate(kinds):
        exe = str(pathlib.Path(d) / f"test{i}.exe")
        subprocess.run(cc + ["-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", *san, "-Iport", "-Isrc/nv2a_dk", "-Isrc", "-Isrc/kernel",
                             "port/phone_map.c", "src/nv2a_dk/dk_phone_map.c", "tests/phone_map/test_main.c", "-o", exe, "-lm", "-lpthread"],
                       cwd=root, check=True)
        run = subprocess.run([exe], capture_output=True, text=True, timeout=240,
                             env=dict(os.environ, TSAN_OPTIONS="report_thread_leaks=0"))   # the last reader is joined by the next
        if run.returncode:
            raise SystemExit(f"{san}: exit {run.returncode}\n{run.stdout}{run.stderr[-4000:]}")
        print(run.stdout.strip(), " ".join(san))
