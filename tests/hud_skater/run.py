"""Compile the DECK tape label's skater (port/hud_skater.h) and drive it
without the game. The override names are made up; the default names are
port/skater_names.h, shared with the phone.

change: the label follows the game's skater number as the change-skater
chain sets it. load: a reading that goes stale while an area loads shows
SIDE B. garage: a skater in the Garage is named the same way. none: no
skater yet, a sentinel, a number past the names, or no names line shows
SIDE B. fit: a long name stays inside the buffer. table: with no options line the
shared table names the skater. override: an options name wins and the
table fills the rest. everyone: all 24 table names fit the label whole.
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
    "change": ["change: the label follows the skater number"],
    "load": ["load: a stale reading shows SIDE B"],
    "garage": ["garage: a skater in the Garage is named the same way"],
    "none": ["none: no skater or no name shows SIDE B"],
    "fit": ["fit: a long name stays inside the buffer"],
    "table": ["table: the shared names are the default"],
    "override": ["override: an options name wins, the table fills the rest"],
    "everyone": ["everyone: all 24 names fit the label whole"],
}

with tempfile.TemporaryDirectory(prefix="hud_skater-") as directory:
    exe = str(pathlib.Path(directory) / "test.exe")
    subprocess.run(cc + ["-std=c11", "-Wall", "-Wextra", "-Iport",
                         "tests/hud_skater/test_main.c", "-o", exe],
                   cwd=root, check=True)
    failed = 0
    for name, logs in cases.items():
        run = subprocess.run([exe, name], capture_output=True, text=True, timeout=10)
        ok = run.returncode == 0 and all(l in run.stdout for l in logs)
        print(("ok   " if ok else "FAIL ") + name + ("" if ok else ": " + run.stderr.strip()))
        failed += not ok
    raise SystemExit(1 if failed else 0)
